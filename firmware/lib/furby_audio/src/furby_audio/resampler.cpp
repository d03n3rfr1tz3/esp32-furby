#include "furby_audio/resampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace furby {
namespace {

constexpr float kPi = 3.14159265f;

float sinc(float x) { return x == 0.0f ? 1.0f : std::sin(kPi * x) / (kPi * x); }

}  // namespace

bool Resampler::begin(int input_rate) {
  if (input_rate < kMinRate || input_rate > kMaxRate) return false;
  history_.fill(0);
  head_ = 0;
  position_ = 0;
  if (input_rate == input_rate_) return true;
  input_rate_ = input_rate;
  step_ = static_cast<float>(input_rate) / static_cast<float>(kSampleRate);
  if (input_rate == kSampleRate) return true;

  // When reducing the rate, everything above the new Nyquist limit has to go first.
  const float cutoff = std::min(1.0f, 1.0f / step_) * 0.92f;
  constexpr float kWidth = kTaps;
  table_.resize((kPhases + 1) * kTaps);
  for (size_t phase = 0; phase <= kPhases; ++phase) {
    float* row = &table_[phase * kTaps];
    const float fraction = static_cast<float>(phase) / static_cast<float>(kPhases);
    float sum = 0;
    for (size_t tap = 0; tap < kTaps; ++tap) {
      const float t = static_cast<float>(tap) - kWidth / 2 + fraction;
      const float window = 0.5f + 0.5f * std::cos(2 * kPi * t / kWidth);
      row[tap] = cutoff * sinc(cutoff * t) * (std::fabs(t) < kWidth / 2 ? window : 0.0f);
      sum += row[tap];
    }
    for (size_t tap = 0; tap < kTaps; ++tap) row[tap] /= sum;  // unity gain at every phase
  }
  return true;
}

void Resampler::push(float sample) {
  history_[head_] = sample;
  history_[head_ + kTaps] = sample;
  head_ = head_ + 1 == kTaps ? 0 : head_ + 1;
}

// history[head_ .. head_ + kTaps) holds the window from the oldest to the newest sample.
float Resampler::interpolate() const {
  const float exact = (1.0f - position_) * static_cast<float>(kPhases);
  const size_t phase = std::min(static_cast<size_t>(exact), kPhases - 1);
  const float blend = exact - static_cast<float>(phase);
  const float* a = &table_[phase * kTaps];
  const float* b = a + kTaps;
  const float* window = &history_[head_];
  float low = 0;
  float high = 0;
  for (size_t i = 0; i < kTaps; ++i) {
    low += window[i] * a[i];
    high += window[i] * b[i];
  }
  return low + (high - low) * blend;
}

Resampler::Progress Resampler::process(const int16_t* in, size_t in_count, int16_t* out,
                                       size_t out_capacity) {
  if (input_rate_ == kSampleRate) {
    const size_t n = std::min(in_count, out_capacity);
    std::memcpy(out, in, n * sizeof(int16_t));
    return {n, n};
  }
  Progress done{0, 0};
  for (;;) {
    // `position_` counts down the input still needed before the next output can be formed.
    while (position_ >= 1.0f) {
      if (done.consumed == in_count) return done;
      push(static_cast<float>(in[done.consumed++]));
      position_ -= 1.0f;
    }
    if (done.produced == out_capacity) return done;
    out[done.produced++] = clip16(interpolate());
    position_ += step_;
  }
}

}  // namespace furby
