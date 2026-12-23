// Sample conversion for the ESP32's internal converters (HW-D2, HW-D3).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace furby {

// 16 bit to the 8 bits of the internal DAC. First-order noise shaping moves the quantisation error
// towards high frequencies, where a small speaker and the ear hear less of it.
class DacShaper {
 public:
  uint8_t convert(int16_t sample) {
    const int32_t wanted = sample + 32768 + error_;
    const int32_t code = wanted < 0 ? 0 : (wanted > 65535 ? 255 : wanted >> 8);
    error_ = wanted - (code << 8) - 128;
    if (error_ > 255 || error_ < -255) error_ = 0;  // clipped, start over
    return static_cast<uint8_t>(code);
  }

 private:
  int32_t error_ = 0;
};

// Halves the rate of the ADC stream (32 kHz to 16 kHz) with a half-band low-pass.
class HalfRate {
 public:
  // Returns true when `out` holds a new sample, i.e. on every second call.
  bool push(int16_t in, int16_t& out);

 private:
  static constexpr int kTaps = 15;
  std::array<int32_t, kTaps> history_{};
  int head_ = 0;
  bool second_ = false;
};

}  // namespace furby
