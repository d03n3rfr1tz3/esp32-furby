#include "furby_motion/motor_budget.h"

#include <algorithm>

namespace furby {

void MotorBudget::configure(Millis window, Millis limit) {
  slot_length_ = std::max<Millis>(window / kSlots, 1);
  limit_ = std::max<Millis>(limit, 1);
  updateExhausted();
}

void MotorBudget::advance(Millis now) {
  const Millis slots_passed = elapsed(now, slot_start_) / slot_length_;
  if (slots_passed == 0) return;
  for (Millis i = 0; i < std::min<Millis>(slots_passed, kSlots); ++i) {
    current_ = (current_ + 1) % kSlots;
    used_ -= slots_[current_];
    slots_[current_] = 0;
  }
  slot_start_ += slots_passed * slot_length_;
  updateExhausted();
}

void MotorBudget::addRun(Millis duration) {
  slots_[current_] += duration;
  used_ += duration;
  updateExhausted();
}

float MotorBudget::load() const {
  return std::min(1.0f, static_cast<float>(used_) / static_cast<float>(limit_));
}

void MotorBudget::updateExhausted() {
  if (used_ >= limit_) {
    exhausted_ = true;
  } else if (used_ <= limit_ - limit_ / 4) {
    exhausted_ = false;
  }
}

}  // namespace furby
