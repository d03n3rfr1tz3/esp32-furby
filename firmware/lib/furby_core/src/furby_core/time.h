// Wrap-safe helpers over a free-running millisecond counter.
#pragma once

#include <cstdint>

namespace furby {

using Millis = uint32_t;

// Time since `since`, correct across the 49-day wrap of the counter.
constexpr Millis elapsed(Millis now, Millis since) { return now - since; }

// A one-shot timer. Unarmed by default, and `expired()` stays false until it is armed.
class Timer {
 public:
  void arm(Millis now, Millis duration) {
    start_ = now;
    duration_ = duration;
    armed_ = true;
  }
  void cancel() { armed_ = false; }
  bool armed() const { return armed_; }
  bool expired(Millis now) const { return armed_ && elapsed(now, start_) >= duration_; }

  // True exactly once per arming.
  bool fire(Millis now) {
    if (!expired(now)) return false;
    armed_ = false;
    return true;
  }

 private:
  Millis start_ = 0;
  Millis duration_ = 0;
  bool armed_ = false;
};

// Wall-clock time as the behaviour layer needs it. `valid` is false until NTP has answered.
struct LocalTime {
  bool valid = false;
  int minute_of_day = 0;  // 0..1439
  int64_t epoch = 0;      // seconds since 1970, for event timestamps
};

}  // namespace furby
