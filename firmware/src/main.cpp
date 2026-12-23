// ESP32 Furby — firmware entry point. Creates the parts, connects them and starts their tasks;
// behaviour lives in lib/ (docs/FSD.md §6.3).
//
//   task     core  priority  owns
//   motion   1     15        motor and cam position, every millisecond
//   audio    1     10        microphone and speaker
//   assist   0     5         the conversation with Home Assistant
//   loop     1     1         behaviour, network supervision, MQTT publishing
//   httpd    0     1         web interface; shares the behaviour through `app_mutex`

#include <Arduino.h>
#include <esp_task_wdt.h>

#include <memory>
#include <mutex>

#include "audio/audio_task.h"
#include "config.h"
#include "furby_app/app.h"
#include "furby_app/web_api.h"
#include "furby_assist/server.h"
#include "furby_assist/session.h"
#include "furby_core/log.h"
#include "furby_motion/motion_controller.h"
#include "furby_motion/shared_motion.h"
#include "furby_version.h"
#include "hal/board.h"
#include "hal/device.h"
#include "hal/motor.h"
#include "platform/boot.h"
#include "platform/mqtt.h"
#include "platform/network.h"
#include "platform/storage.h"
#include "platform/web.h"

namespace {

constexpr const char* kTag = "main";
constexpr uint32_t kLoopMs = 10;

FlashStorage storage;
furby::ConfigStore config_store(storage);
furby::Settings stored_settings;
furby::Settings settings;  // in effect
Network network;

Tb6612Motor motor;
CamInterrupts cam;
furby::MotionController motion_controller(motor, cam);
furby::SharedMotion motion(motion_controller);

SharedAdc shared_adc;
Board board(shared_adc);
Device device(board, network);

MqttClient mqtt;

// Created in setup(), and not at all in safe mode. The audio buffers are large, and a good part of
// the heap only becomes available once the Arduino core has released what Bluetooth would need.
struct Behaviour {
  furby::Capture capture;
  furby::Playback playback;
  furby::AssistPort assist;
  furby::App app{{device, motion, playback, capture, assist, mqtt, config_store},
                 {FURBY_HOSTNAME, FURBY_VERSION},
                 esp_random()};
};
std::unique_ptr<Behaviour> behaviour;
std::mutex app_mutex;

void serialLog(furby::LogLevel level, const char* tag, const char* message) {
  static constexpr char kLetters[] = {'E', 'W', 'I', 'D'};
  Serial.printf("[%8lu] %c %s: %s\n", static_cast<unsigned long>(millis()),
                kLetters[static_cast<int>(level)], tag, message);
}

void loadSettings() {
  const std::vector<furby::Issue> issues = config_store.loadSettings(stored_settings);
  settings = stored_settings;
  for (const furby::Issue& issue : issues) {
    furby::logf(issue.error ? furby::LogLevel::kError : furby::LogLevel::kWarn, kTag, "%s: %s",
                issue.key.c_str(), issue.message.c_str());
  }
  if (!furby::hasErrors(issues)) return;
  FURBY_LOGE(kTag, "contradictory settings, leaving motor and audio off");
  settings.motion.enabled = false;
  settings.audio.mic = furby::MicKind::kNone;
  settings.audio.speaker = furby::SpeakerKind::kNone;
}

void assistTask(void*) {
  esp_task_wdt_add(nullptr);
  static furby::SatelliteSession session(settings.voice, behaviour->assist, behaviour->capture,
                                         behaviour->playback);
  static furby::SatelliteServer server(session, {FURBY_HOSTNAME, FURBY_VERSION});
  while (!server.listen(static_cast<uint16_t>(settings.voice.port))) {
    FURBY_LOGE(kTag, "cannot listen on port %d", static_cast<int>(settings.voice.port));
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
  for (;;) {
    esp_task_wdt_reset();
    server.poll(millis(), 10);
  }
}

void startBehaviour() {
  loadSettings();
  motor.begin(settings);
  cam.begin(settings);
  motion.configure(settings.motion);
  startMotionTask([](uint32_t now) { motion.tick(now); });

  board.begin(settings);
  device.begin(settings.pins);
  behaviour = std::make_unique<Behaviour>();
  behaviour->app.begin(stored_settings, settings, millis());
  audio_task::start(settings, behaviour->capture, behaviour->playback, shared_adc);
  FURBY_LOGI(kTag, "%lu bytes of heap left before the network starts",
             static_cast<unsigned long>(ESP.getFreeHeap()));
}

// Before an update is written: from then on nothing may move. The web interface is shut out for
// good, because an update always ends in a restart.
void bringToRest() {
  app_mutex.lock();
  furby::Settings::Motion locked = settings.motion;
  locked.enabled = false;
  motion.configure(locked);
  board.setEyes(0);
}

furby::WebReply handleWeb(const std::string& method, const std::string& path,
                          const std::string& body) {
  const std::scoped_lock lock(app_mutex);
  return boot::safeMode() ? furby::handleSafeModeRequest(config_store, device, method, path)
                          : furby::handleWebRequest(behaviour->app, method, path, body);
}

void startNetworkServices() {
  if (Network::adminEnabled()) web::begin(handleWeb);
  if (boot::safeMode()) return;
  xTaskCreatePinnedToCore(assistTask, "assist", 8192, nullptr, 5, nullptr, 0);
  furby::App& app = behaviour->app;
  mqtt.begin(app.link().availabilityTopic(), app.link().commandFilter(),
             {[](bool connected) { behaviour->app.onMqttConnection(connected); },
              [](std::string topic, std::string payload) {
                behaviour->app.onMqttMessage(std::move(topic), std::move(payload));
              }});
}

}  // namespace

void setup() {
  Serial.begin(115200);
  furby::setLogSink(serialLog);
  FURBY_LOGI(kTag, "esp32-furby %s on %s, %lu MB flash, last reset: %s", FURBY_VERSION,
             ESP.getChipModel(), static_cast<unsigned long>(ESP.getFlashChipSize() >> 20),
             boot::resetReason());

  boot::begin();
  storage.begin();
  if (!boot::safeMode()) startBehaviour();
  network.begin(boot::safeMode() ? 0 : static_cast<uint16_t>(settings.voice.port), bringToRest);
  startNetworkServices();
  enableLoopWDT();
}

void loop() {
  const furby::Millis now = millis();
  network.tick(now);
  {
    const std::scoped_lock lock(app_mutex);
    if (behaviour) behaviour->app.tick(now);
    // Writes to flash now and then, which must not happen while the encoder is being counted.
    const furby::MotionState state = motion.status().state;
    if (state != furby::MotionState::kMoving && state != furby::MotionState::kHoming) {
      boot::tick(now, network.everConnected());
    }
  }
  device.noteLoopTime(millis() - now);
  delay(kLoopMs);
}
