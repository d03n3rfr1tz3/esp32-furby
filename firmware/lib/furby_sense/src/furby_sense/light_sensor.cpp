#include "furby_sense/light_sensor.h"

#include <algorithm>
#include <cmath>

namespace furby {
namespace {

constexpr float kTimeConstantMs = 150;
constexpr Millis kSampleEvery = 100;
constexpr Millis kRefractoryMs = 1500;  // one event per change, not one per sample of it
constexpr float kNoiseFloor = 0.02f;    // in near darkness, 10 % of nothing is noise

}  // namespace

LightEvent LightSensor::update(Millis now, float reading) {
  if (config_.light_inverted) reading = 1.0f - reading;
  reading = std::clamp(reading, 0.0f, 1.0f);
  if (!started_) {
    started_ = true;
    level_ = reading;
    history_.fill(reading);
    last_sample_ = now;
    last_update_ = now;
  }
  const float dt = static_cast<float>(elapsed(now, last_update_));
  last_update_ = now;
  level_ += (reading - level_) * (1.0f - std::exp(-dt / kTimeConstantMs));

  const float dark_below = static_cast<float>(config_.light_dark_pct) / 100.0f;
  const float bright_above = static_cast<float>(config_.light_bright_pct) / 100.0f;
  if (!dark_ && level_ < dark_below) {
    dark_ = true;
    dark_since_ = now;
  } else if (dark_ && level_ > bright_above) {
    dark_ = false;
  }

  if (elapsed(now, last_sample_) < kSampleEvery) return LightEvent::kNone;
  last_sample_ = now;
  const float before = history_[next_];
  history_[next_] = level_;
  next_ = (next_ + 1) % kHistory;

  if (refractory_.armed() && !refractory_.fire(now)) return LightEvent::kNone;
  const float change = level_ - before;
  const float threshold =
      std::max(kNoiseFloor, before * static_cast<float>(config_.light_change_pct) / 100.0f);
  if (std::fabs(change) <= threshold) return LightEvent::kNone;
  refractory_.arm(now, kRefractoryMs);
  return change > 0 ? LightEvent::kBrighter : LightEvent::kDarker;
}

}  // namespace furby
