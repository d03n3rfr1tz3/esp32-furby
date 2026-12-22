// Ambient light: a smoothed level, sudden changes and a dark/bright state (F-21).
#pragma once

#include <array>
#include <cstdint>

#include "furby_config/settings.h"
#include "furby_core/time.h"

namespace furby {

enum class LightEvent : uint8_t { kNone, kBrighter, kDarker };

class LightSensor {
 public:
  void configure(const Settings::Sense& config) { config_ = config; }

  // `reading` is the ADC value scaled to 0..1. Call at a steady rate, 10-100 Hz.
  LightEvent update(Millis now, float reading);

  float level() const { return level_; }
  bool dark() const { return dark_; }
  // How long it has been dark, 0 while bright.
  Millis darkFor(Millis now) const { return dark_ ? elapsed(now, dark_since_) : 0; }

 private:
  static constexpr int kHistory = 10;  // one second in steps of 100 ms

  Settings::Sense config_;
  bool started_ = false;
  float level_ = 0;
  std::array<float, kHistory> history_{};
  int next_ = 0;
  Millis last_sample_ = 0;
  Millis last_update_ = 0;
  Timer refractory_;
  bool dark_ = false;
  Millis dark_since_ = 0;
};

}  // namespace furby
