// Streaming sample-rate converter to the device's 16 kHz (windowed sinc, polyphase).
//
// Home Assistant sends speech at whatever rate the voice was rendered in, typically 22.05 kHz.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "furby_audio/format.h"

namespace furby {

class Resampler {
 public:
  static constexpr int kMinRate = 8000;
  static constexpr int kMaxRate = 48000;

  // False when the rate is unsupported. Clears the history.
  bool begin(int input_rate);

  struct Progress {
    size_t consumed;  // input samples used
    size_t produced;  // output samples written
  };
  Progress process(const int16_t* in, size_t in_count, int16_t* out, size_t out_capacity);

 private:
  static constexpr size_t kPhases = 32;
  static constexpr size_t kTaps = 32;

  void push(float sample);
  float interpolate() const;

  int input_rate_ = 0;
  float step_ = 1;                          // input samples per output sample
  float position_ = 0;                      // of the next output, relative to the newest input
  std::vector<float> table_;                // (kPhases + 1) x kTaps, built once per rate
  std::array<float, 2 * kTaps> history_{};  // written twice, so a window is always contiguous
  size_t head_ = 0;
};

}  // namespace furby
