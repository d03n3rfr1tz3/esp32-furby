// Conditioning that makes a cheap microphone usable (F-41): high-pass, gain, look-ahead limiter.
// The parameters are those of docs/FSD.md Appendix B1.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "furby_audio/format.h"

namespace furby {

// Second-order Butterworth high-pass.
class HighPass {
 public:
  void configure(float cutoff_hz);
  float process(float x) {
    const float y = b0_ * x + z1_;
    z1_ = b1_ * x - a1_ * y + z2_;
    z2_ = b2_ * x - a2_ * y;
    return y;
  }
  void reset() { z1_ = z2_ = 0; }

 private:
  float b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
  float z1_ = 0, z2_ = 0;
};

// Peak limiter. The signal waits in a delay line while the gain comes down, so a peak is already
// attenuated when it arrives and never clips.
class Limiter {
 public:
  static constexpr size_t kLookahead = 160;  // 10 ms

  float process(float x);
  void reset();

 private:
  std::array<float, kLookahead> delay_{};
  size_t position_ = 0;
  float envelope_ = 0;
  float gain_ = 1;
  size_t hold_ = 0;
};

class MicChain {
 public:
  void configure(int highpass_hz, int gain_db);
  void reset();
  // Processes in place. The output lags the input by Limiter::kLookahead samples.
  void process(int16_t* samples, size_t count);
  // Level of the last block in dBFS, after the high-pass and before the gain.
  float levelDb() const { return level_db_; }

 private:
  HighPass highpass_;
  Limiter limiter_;
  float gain_ = 1;
  float level_db_ = kDbFloor;
};

}  // namespace furby
