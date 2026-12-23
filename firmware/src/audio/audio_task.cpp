#include "audio/audio_task.h"

#include <Arduino.h>
#include <esp_task_wdt.h>

#include <algorithm>
#include <atomic>

#include "audio/analog_devices.h"
#include "audio/drivers.h"
#include "audio/i2s_devices.h"
#include "furby_core/log.h"

using furby::kBlockSamples;
using furby::kNoPin;

AudioDevices createAudioDevices(const furby::Settings& settings, SharedAdc& shared_adc) {
  AudioDevices devices;
  const std::shared_ptr<I2sPort> port = I2sPort::create(settings);
  switch (settings.audio.mic) {
    case furby::MicKind::kNone:
      break;
    case furby::MicKind::kI2s:
      if (port) devices.microphone = makeI2sMicrophone(port, settings.audio.mic_right_channel);
      break;
    case furby::MicKind::kPdm:
      devices.microphone = makePdmMicrophone(settings);
      break;
    case furby::MicKind::kAnalog:
      devices.microphone = makeAnalogMicrophone(settings, shared_adc);
      break;
  }
  switch (settings.audio.speaker) {
    case furby::SpeakerKind::kNone:
      break;
    case furby::SpeakerKind::kI2s:
      if (port) devices.speaker = makeI2sSpeaker(port);
      break;
    case furby::SpeakerKind::kDac:
      devices.speaker = makeDacSpeaker(settings);
      break;
  }
  return devices;
}

namespace audio_task {
namespace {

constexpr const char* kTag = "audio";
constexpr uint32_t kBlockMs = 1000 * kBlockSamples / furby::kSampleRate;
constexpr uint32_t kRetryMs = 5000;
// What a microphone delivers right after power-up is a settling transient, not sound.
constexpr int kSettlingBlocks = 3;

struct Context {
  furby::Settings settings;
  furby::Capture* capture;
  furby::Playback* playback;
  AudioDevices devices;
  bool playing = false;
  bool listening = false;
  int settling = 0;
  uint32_t retry_at = 0;
};

Context context;
std::atomic<bool> microphone_works{false};
std::atomic<bool> speaker_works{false};
std::atomic<uint32_t> worst_block_us{0};

void note(uint32_t started_us) {
  const uint32_t spent = micros() - started_us;
  if (spent > worst_block_us) worst_block_us = spent;
}

void amplifier(bool on) {
  const int32_t pin = context.settings.pins.amp_enable;
  if (pin != kNoPin) digitalWrite(pin, on ? HIGH : LOW);
}

void stopListening() {
  if (!context.listening) return;
  context.devices.microphone->stop();
  context.listening = false;
}

void play(const int16_t* block) {
  if (!context.playing) {
    stopListening();
    context.playing = true;
    speaker_works = context.devices.speaker && context.devices.speaker->start();
    if (speaker_works) amplifier(true);
  }
  // Without a working speaker the stream still runs at its natural pace, so that everything
  // waiting for its end carries on.
  if (speaker_works && !context.devices.speaker->write(block, kBlockSamples)) {
    FURBY_LOGW(kTag, "speaker stopped taking data");
    speaker_works = false;  // until the next time something is played
  }
  if (!speaker_works) vTaskDelay(pdMS_TO_TICKS(kBlockMs));
}

void stopPlaying() {
  if (!context.playing) return;
  amplifier(false);
  if (context.devices.speaker) context.devices.speaker->stop();
  context.playing = false;
}

void listen(int16_t* block) {
  if (!context.devices.microphone) {
    vTaskDelay(pdMS_TO_TICKS(kBlockMs));
    return;
  }
  if (!context.listening) {
    if (static_cast<int32_t>(millis() - context.retry_at) < 0) {
      vTaskDelay(pdMS_TO_TICKS(kBlockMs));
      return;
    }
    context.listening = context.devices.microphone->start();
    microphone_works = context.listening;
    context.settling = kSettlingBlocks;
    context.capture->resume();
    if (!context.listening) context.retry_at = millis() + kRetryMs;
    return;
  }
  if (!context.devices.microphone->read(block, kBlockSamples)) {
    FURBY_LOGW(kTag, "microphone stopped delivering, restarting it");
    microphone_works = false;
    stopListening();
    context.retry_at = millis() + kRetryMs;
    return;
  }
  if (context.settling > 0) {
    --context.settling;
    return;
  }
  const uint32_t started = micros();
  context.capture->feed(block, kBlockSamples);
  note(started);
}

void run(void*) {
  esp_task_wdt_add(nullptr);
  static int16_t block[kBlockSamples];
  for (;;) {
    esp_task_wdt_reset();
    const uint32_t started = micros();
    if (context.playback->render(block, kBlockSamples)) {
      note(started);
      play(block);
    } else {
      stopPlaying();
      listen(block);
    }
  }
}

}  // namespace

void start(const furby::Settings& settings, furby::Capture& capture, furby::Playback& playback,
           SharedAdc& shared_adc) {
  context.settings = settings;
  context.capture = &capture;
  context.playback = &playback;
  if (settings.pins.amp_enable != kNoPin) {
    pinMode(settings.pins.amp_enable, OUTPUT);
    amplifier(false);
  }
  context.devices = createAudioDevices(settings, shared_adc);
  speaker_works = context.devices.speaker != nullptr;
  xTaskCreatePinnedToCore(run, "audio", 6144, nullptr, 10, nullptr, 1);
}

bool microphoneWorks() { return microphone_works; }
bool speakerWorks() { return speaker_works; }
uint32_t worstBlockUs() { return worst_block_us; }
void resetWorstBlock() { worst_block_us = 0; }

}  // namespace audio_task
