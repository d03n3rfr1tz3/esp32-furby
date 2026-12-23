// The input side: conditioned microphone audio on its way to the network (F-41).
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "furby_audio/mic_chain.h"
#include "furby_core/ring_buffer.h"

namespace furby {

class Capture {
 public:
  Capture() : ring_(kRingSamples) {}

  // --- network task -----------------------------------------------------------------------
  void start() {
    ring_.clear();
    active_ = true;
  }
  void stop() { active_ = false; }
  size_t read(int16_t* out, size_t count) { return ring_.read(out, count); }
  size_t available() const { return ring_.used(); }

  // --- audio task -------------------------------------------------------------------------
  bool active() const { return active_; }
  // Call when the microphone comes back after a pause.
  void resume() { chain_.reset(); }
  // Conditions one raw block from the driver and queues it.
  void feed(int16_t* samples, size_t count) {
    if (reconfigured_.exchange(false)) chain_.configure(highpass_hz_, gain_db_);
    chain_.process(samples, count);
    level_db_ = chain_.levelDb();
    if (active_ && ring_.write(samples, count) < count) ++overruns_;
  }

  // --- any task ---------------------------------------------------------------------------
  void configure(int highpass_hz, int gain_db) {
    highpass_hz_ = highpass_hz;
    gain_db_ = gain_db;
    reconfigured_ = true;
  }
  float levelDb() const { return level_db_; }
  uint32_t overruns() const { return overruns_; }

 private:
  // Has to outlast the longest `voice.handover_ms`, or the start of a sentence is lost.
  static constexpr size_t kRingSamples = kSampleRate * 3 / 4;

  RingBuffer<int16_t> ring_;
  MicChain chain_;
  std::atomic<bool> active_{false};
  std::atomic<float> level_db_{kDbFloor};
  std::atomic<uint32_t> overruns_{0};
  std::atomic<int> highpass_hz_{0};
  std::atomic<int> gain_db_{0};
  std::atomic<bool> reconfigured_{false};
};

}  // namespace furby
