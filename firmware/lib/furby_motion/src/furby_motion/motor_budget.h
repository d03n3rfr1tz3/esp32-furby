// The mechanical duty budget of F-72: run time within a rolling window.
//
// The window is divided into slots; run time leaves the budget one slot at a time. Once the
// limit is hit, the motor stays off until a quarter of the budget is free again, which gives the
// gearbox a real pause instead of a stutter at the edge of the limit.
#pragma once

#include <array>
#include <cstdint>

#include "furby_core/time.h"

namespace furby {

class MotorBudget {
 public:
  void configure(Millis window, Millis limit);
  void advance(Millis now);
  void addRun(Millis duration);

  bool available() const { return !exhausted_; }
  Millis used() const { return used_; }
  // 0 = fresh, 1 = spent. Talk and idle animation thin themselves out along this value.
  float load() const;

 private:
  static constexpr int kSlots = 30;
  void updateExhausted();

  std::array<Millis, kSlots> slots_{};
  int current_ = 0;
  Millis slot_start_ = 0;
  Millis slot_length_ = 2000;
  Millis limit_ = 20000;
  Millis used_ = 0;
  bool exhausted_ = false;
};

}  // namespace furby
