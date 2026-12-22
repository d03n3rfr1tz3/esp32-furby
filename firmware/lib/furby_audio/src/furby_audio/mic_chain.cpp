#include "furby_audio/mic_chain.h"

#include <algorithm>
#include <cmath>

namespace furby {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kCeiling = 8192.0f;  // -12 dBFS
constexpr float kAttack = 0.05f;     // the gain is down within about 4 ms
constexpr float kRecover = 0.0005f;  // and back over about 125 ms; faster pumps audibly
constexpr float kRelease = 0.9993f;  // envelope decay after the hold, about 90 ms

}  // namespace

void HighPass::configure(float cutoff_hz) {
  const float w = 2 * kPi * cutoff_hz / static_cast<float>(kSampleRate);
  const float alpha = std::sin(w) / std::sqrt(2.0f);
  const float a0 = 1 + alpha;
  b0_ = (1 + std::cos(w)) / 2 / a0;
  b1_ = -2 * b0_;
  b2_ = b0_;
  a1_ = -2 * std::cos(w) / a0;
  a2_ = (1 - alpha) / a0;
}

float Limiter::process(float x) {
  const float magnitude = std::fabs(x);
  if (magnitude > envelope_) {
    envelope_ = magnitude;
    hold_ = kLookahead;
  } else if (hold_ > 0) {
    --hold_;
  } else {
    envelope_ *= kRelease;
  }
  const float target = envelope_ > kCeiling ? kCeiling / envelope_ : 1.0f;
  gain_ += (target - gain_) * (target < gain_ ? kAttack : kRecover);
  const float out = delay_[position_] * gain_;
  delay_[position_] = x;
  position_ = position_ + 1 == kLookahead ? 0 : position_ + 1;
  return out;
}

void Limiter::reset() { *this = Limiter{}; }

void MicChain::configure(int highpass_hz, int gain_db) {
  highpass_.configure(static_cast<float>(highpass_hz));
  gain_ = std::pow(10.0f, static_cast<float>(gain_db) / 20.0f);
}

void MicChain::reset() {
  highpass_.reset();
  limiter_.reset();
  level_db_ = kDbFloor;
}

void MicChain::process(int16_t* samples, size_t count) {
  if (count == 0) return;
  float energy = 0;
  for (size_t i = 0; i < count; ++i) {
    const float filtered = highpass_.process(static_cast<float>(samples[i]));
    energy += filtered * filtered;
    samples[i] = clip16(limiter_.process(filtered * gain_));
  }
  const float rms = std::sqrt(energy / static_cast<float>(count)) / 32768.0f;
  level_db_ = rms > 0 ? std::max(kDbFloor, 20 * std::log10(rms)) : kDbFloor;
}

}  // namespace furby
