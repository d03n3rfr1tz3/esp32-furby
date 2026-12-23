// The Furby without a Furby: everything from lib/ as a Linux program, with a gearbox, microphone
// and speaker made of software, but real threads, real time and a real Wyoming socket.
//
// It is driven by one JSON object per line on stdin and answers the same way on stdout:
//
//   in   {"input": "tummy", "value": true}       tummy, tongue, back, tilted, dock, light, battery
//        {"clock": 1380}                         minute of the day
//        {"ir": "hello1"}                        an infrared message arrives
//        {"block": true}                         somebody holds the gearbox
//        {"microphone": 0.3}                     amplitude of a 440 Hz tone
//        {"mqtt": "<topic>", "payload": "..."}
//        {"web": "GET /api/status", "body": ""}
//   out  {"port": 12345}                         once, the Wyoming port
//        {"mqtt": "<topic>", "payload": "...", "retain": false}
//        {"status": 200, "body": "..."}          one per web request, in order
//        {"eyes": 1.0}, {"ir_sent": 3}, {"speaker": <peak>}, {"restart": true}
//
// The settings come from the JSON file named on the command line, in the format of the device.

#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include "../test/support/fake_gearbox.h"
#include "../test/support/fake_hardware.h"
#include "../test/support/memory_blobs.h"
#include "furby_app/app.h"
#include "furby_app/web_api.h"
#include "furby_assist/server.h"
#include "furby_core/log.h"
#include "furby_motion/motion_controller.h"

using namespace furby;

namespace {

constexpr const char* kName = "d03n3rFurby";

Millis now() {
  static const auto start = std::chrono::steady_clock::now();
  return static_cast<Millis>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - start)
                                 .count()) +
         1;
}

void emit(const JsonDocument& line) {
  std::string text;
  serializeJson(line, text);
  std::printf("%s\n", text.c_str());
  std::fflush(stdout);
}

template <typename T>
void emit(const char* key, T value) {
  JsonDocument line;
  line[key] = value;
  emit(line);
}

class StdoutMqtt : public MqttPort {
 public:
  bool publish(const std::string& topic, const std::string& payload, bool retain) override {
    JsonDocument line;
    line["mqtt"] = topic;
    line["payload"] = payload;
    line["retain"] = retain;
    emit(line);
    return true;
  }
};

// Moves on by a millisecond whenever the controller looks, and hence under the controller's lock.
class LiveGearbox : public FakeGearbox {
 public:
  Reading read() override {
    blocked = hold;
    step();
    return FakeGearbox::read();
  }
  std::atomic<bool> hold{false};
};

struct Simulation {
  explicit Simulation(const Settings& loaded) : settings(loaded) {
    motion.configure(settings.motion);
    hardware.inputs.light = 0.5f;
    hardware.inputs.battery_volts = 1.25f;
    hardware.inputs.dock = true;
    hardware.setTime(12);
    hardware.system.microphone_works = hardware.system.speaker_works = true;
    hardware.system.reset_reason = "simulated";
  }

  void runMotion() {
    auto next = std::chrono::steady_clock::now();
    while (running) {
      motion.tick(now());
      next += std::chrono::milliseconds(1);
      std::this_thread::sleep_until(next);
    }
  }

  void runAudio() {
    int16_t block[kBlockSamples];
    float phase = 0;
    auto next = std::chrono::steady_clock::now();
    while (running) {
      if (playback.render(block, kBlockSamples)) {
        for (const int16_t sample : block) {
          speaker_peak = std::max<int>(speaker_peak, std::abs(sample));
        }
      } else {
        for (int16_t& sample : block) {
          phase += 440.0f * 6.2831853f / kSampleRate;
          sample = static_cast<int16_t>(microphone * 32767.0f * std::sin(phase));
        }
        capture.resume();
        capture.feed(block, kBlockSamples);
      }
      next += std::chrono::milliseconds(1000 * kBlockSamples / kSampleRate);
      std::this_thread::sleep_until(next);
    }
  }

  void runAssist() {
    SatelliteSession session(settings.voice, assist, capture, playback);
    SatelliteServer server(session, {kName, "0"});
    if (server.listen(0)) port = server.port();
    while (running) server.poll(now(), 10);
  }

  void handle(const std::string& text) {
    JsonDocument line;
    if (deserializeJson(line, text) != DeserializationError::Ok) return;
    if (const char* input = line["input"]) {
      setInput(input, line["value"]);
    } else if (line["clock"].is<int>()) {
      hardware.setTime(0, line["clock"]);
    } else if (line["ir"].is<const char*>()) {
      hardware.incoming_ir = irMessageFromName(line["ir"]);
    } else if (line["block"].is<bool>()) {
      gearbox.hold = line["block"].as<bool>();
    } else if (line["microphone"].is<float>()) {
      microphone = line["microphone"].as<float>();
    } else if (line["mqtt"].is<const char*>()) {
      app.onMqttMessage(line["mqtt"], line["payload"]);
    } else if (line["web"].is<const char*>()) {
      const std::string request = line["web"];
      const size_t space = request.find(' ');
      WebReply reply = handleWebRequest(app, request.substr(0, space), request.substr(space + 1),
                                        line["body"] | "");
      std::string body = reply.body;
      while (reply.more && reply.more(reply.body)) body += reply.body;
      JsonDocument answer;
      answer["status"] = reply.status;
      answer["body"] = body;
      emit(answer);
    }
  }

  void setInput(const std::string& name, JsonVariantConst value) {
    Inputs& inputs = hardware.inputs;
    if (name == "tummy") inputs.tummy = value;
    if (name == "tongue") inputs.tongue = value;
    if (name == "back") inputs.back = value;
    if (name == "tilted") inputs.tilted = value;
    if (name == "dock") inputs.dock = value;
    if (name == "light") inputs.light = value;
    if (name == "battery") inputs.battery_volts = value;
  }

  // Until stdin is closed.
  void run() {
    app.begin(settings, now());
    app.onMqttConnection(true);
    std::thread motion_thread([this] { runMotion(); });
    std::thread audio_thread([this] { runAudio(); });
    std::thread assist_thread([this] { runAssist(); });
    std::string pending;
    bool announced = false;
    while (readInput(pending)) {
      app.tick(now());
      hardware.system.uptime_s = now() / 1000;
      if (!announced && port != 0) {
        announced = true;
        emit("port", port.load());
      }
      report();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    running = false;
    motion_thread.join();
    audio_thread.join();
    assist_thread.join();
  }

  bool readInput(std::string& pending) {
    pollfd input{STDIN_FILENO, POLLIN, 0};
    while (::poll(&input, 1, 0) > 0) {
      char buffer[4096];
      const ssize_t size = ::read(STDIN_FILENO, buffer, sizeof(buffer));
      if (size <= 0) return false;
      pending.append(buffer, static_cast<size_t>(size));
      for (size_t end = 0; (end = pending.find('\n')) != std::string::npos;) {
        handle(pending.substr(0, end));
        pending.erase(0, end + 1);
      }
    }
    return true;
  }

  void report() {
    if (hardware.eyes != last_eyes) emit("eyes", last_eyes = hardware.eyes);
    if (hardware.sent_ir.size() != last_ir) {
      last_ir = hardware.sent_ir.size();
      emit("ir_sent", last_ir);
    }
    if (hardware.restarts > 0 && !restart_reported) emit("restart", restart_reported = true);
    if (const int peak = speaker_peak.exchange(0); peak > 0) emit("speaker", peak);
  }

  Settings settings;
  LiveGearbox gearbox;
  MotionController controller{gearbox, gearbox};
  SharedMotion motion{controller};
  FakeHardware hardware;
  Playback playback;
  Capture capture;
  AssistPort assist;
  StdoutMqtt mqtt;
  MemoryBlobs blobs;
  ConfigStore store{blobs};
  App app{{hardware, motion, playback, capture, assist, mqtt, store}, {kName, "0"}, 1};

  std::atomic<bool> running{true};
  std::atomic<float> microphone{0.1f};
  std::atomic<int> speaker_peak{0};
  std::atomic<int> port{0};
  float last_eyes = -1;
  size_t last_ir = 0;
  bool restart_reported = false;
};

}  // namespace

int main(int argc, char** argv) {
  setLogSink([](LogLevel, const char* tag, const char* message) {
    std::fprintf(stderr, "%8u %s: %s\n", static_cast<unsigned>(now()), tag, message);
  });
  Settings settings;
  if (argc > 1) {
    const std::ifstream file(argv[1]);
    std::stringstream text;
    text << file.rdbuf();
    JsonDocument document;
    if (deserializeJson(document, text.str()) != DeserializationError::Ok) return 2;
    std::vector<Issue> issues = settingsFromJson(document.as<JsonObjectConst>(), settings);
    for (Issue& issue : validateSettings(settings)) issues.push_back(std::move(issue));
    for (const Issue& issue : issues) {
      std::fprintf(stderr, "%s: %s\n", issue.key.c_str(), issue.message.c_str());
    }
    if (hasErrors(issues)) return 2;
  }
  Simulation(settings).run();
  return 0;
}
