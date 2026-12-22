// The one sample format inside the device: 16-bit mono at 16 kHz. It is what speech-to-text
// wants, and it lets a microphone and an amplifier share one I2S clock.
#pragma once

#include <cstddef>
#include <cstdint>

namespace furby {

inline constexpr int kSampleRate = 16000;
inline constexpr size_t kBlockSamples = 256;  // 16 ms
inline constexpr float kDbFloor = -96.0f;

constexpr int16_t clip16(float value) {
  if (value >= 32767.0f) return 32767;
  if (value <= -32768.0f) return -32768;
  return static_cast<int16_t>(value);
}

}  // namespace furby
