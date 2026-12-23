// Host benchmarks of the code that runs continuously. A PC is far faster than an ESP32, so the
// numbers say nothing about the device, whose own timing is in its diagnostics. What they do catch
// is a change that makes something many times slower; the limits are loose enough for a busy CI
// machine.
#include <unity.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../support/fake_gearbox.h"
#include "../support/fake_hardware.h"
#include "../support/fake_motion.h"
#include "../support/fake_mqtt.h"
#include "../support/memory_blobs.h"
#include "furby_app/app.h"
#include "furby_assist/wire.h"
#include "furby_audio/mic_chain.h"
#include "furby_audio/playback.h"
#include "furby_audio/resampler.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

// Fastest of several rounds: the one least disturbed by whatever else the machine does.
template <typename F>
void measure(const char* name, double limit_us, F&& body) {
  using Clock = std::chrono::steady_clock;
  constexpr int kRounds = 15;
  constexpr int kPerRound = 200;
  double best = 1e9;
  for (int round = 0; round < kRounds; ++round) {
    const auto start = Clock::now();
    for (int i = 0; i < kPerRound; ++i) body();
    const std::chrono::duration<double, std::micro> took = Clock::now() - start;
    best = std::min(best, took.count() / kPerRound);
  }
  char line[120];
  snprintf(line, sizeof line, "%s: %.2f us, limit %.0f us", name, best, limit_us);
  TEST_MESSAGE(line);
  TEST_ASSERT_TRUE_MESSAGE(best < limit_us, line);
}

std::vector<int16_t> sine(size_t count) {
  std::vector<int16_t> samples(count);
  for (size_t i = 0; i < count; ++i) {
    samples[i] = static_cast<int16_t>(8000 * std::sin(0.17 * static_cast<double>(i)));
  }
  return samples;
}

}  // namespace

void bench_microphone_block() {
  MicChain chain;
  chain.configure(120, 24);
  const auto input = sine(kBlockSamples);
  measure("microphone chain, 16 ms block", 40, [&] {
    auto block = input;
    chain.process(block.data(), block.size());
  });
}

void bench_resampler_block() {
  Resampler resampler;
  TEST_ASSERT_TRUE(resampler.begin(22050));
  const auto input = sine(353);  // 16 ms
  int16_t out[kBlockSamples * 2];
  measure("resampler 22.05 to 16 kHz, 16 ms", 100,
          [&] { resampler.process(input.data(), input.size(), out, std::size(out)); });
}

void bench_playback_block() {
  Playback playback;
  AudioFormat format;
  format.rate = 22050;
  TEST_ASSERT_TRUE(playback.beginSpeech(format));
  const auto input = sine(353);
  int16_t out[kBlockSamples];
  measure("speech in and out, 16 ms", 120, [&] {
    playback.writeSpeech(reinterpret_cast<const uint8_t*>(input.data()), input.size() * 2);
    playback.render(out, kBlockSamples);
  });
}

void bench_wyoming_parser() {
  struct Sink : EventHandler {
    size_t bytes = 0;
    void onEvent(const std::string&, JsonVariantConst, size_t) override {}
    size_t onPayload(const uint8_t*, size_t size) override {
      bytes += size;
      return size;
    }
  } sink;
  JsonDocument data;
  data["rate"] = 22050;
  data["width"] = 2;
  data["channels"] = 1;
  const auto audio = sine(1024);
  std::string wire;
  appendEvent(wire, "audio-chunk", data.as<JsonObjectConst>(),
              reinterpret_cast<const uint8_t*>(audio.data()), audio.size() * 2);
  EventReader reader;
  const auto* bytes = reinterpret_cast<const uint8_t*>(wire.data());
  measure("Wyoming event with 2 KiB of audio", 30,
          [&] { TEST_ASSERT_EQUAL(wire.size(), reader.feed(bytes, wire.size(), sink)); });
  TEST_ASSERT_FALSE(reader.failed());
}

void bench_app_tick() {
  FakeHardware hardware;
  FakeMotion motion;
  Playback playback;
  Capture capture;
  AssistPort assist;
  FakeMqtt mqtt;
  MemoryBlobs blobs;
  ConfigStore store{blobs};
  App app{{hardware, motion, playback, capture, assist, mqtt, store}, {"Furby", "1.0"}, 7};
  hardware.setTime(12);
  Millis now = 1000;
  app.begin(Settings{}, now);
  app.onMqttConnection(true);
  for (int i = 0; i < 500; ++i) app.tick(now += 10);  // discovery is over
  measure("behaviour tick", 20, [&] { app.tick(now += 10); });
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(bench_microphone_block);
  RUN_TEST(bench_resampler_block);
  RUN_TEST(bench_playback_block);
  RUN_TEST(bench_wyoming_parser);
  RUN_TEST(bench_app_tick);
  return UNITY_END();
}
