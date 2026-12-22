// Records what the behaviour layer asks of the motor; moves complete after a fixed time.
#pragma once

#include <vector>

#include "furby_motion/shared_motion.h"

class FakeMotion : public furby::MotionPort {
 public:
  bool home() override {
    ++homings;
    return true;
  }
  bool moveTo(int32_t step) override {
    if (!accept) return false;
    moves.push_back(step);
    if (step != current.position) {
      current.state = furby::MotionState::kMoving;
      remaining = move_ms;
      current.position = step;
    }
    return true;
  }
  bool jog(int32_t steps) override {
    jogs.push_back(steps);
    return accept;
  }
  void stop() override {
    ++stops;
    current.state = furby::MotionState::kIdle;
  }
  void setDocked(bool value) override { docked = value; }
  void configure(const furby::Settings::Motion& config) override { last_config = config; }
  furby::MotionStatus status() const override { return current; }

  void advance(uint32_t ms) {
    if (current.state != furby::MotionState::kMoving) return;
    remaining = remaining > ms ? remaining - ms : 0;
    if (remaining == 0) current.state = furby::MotionState::kIdle;
  }

  FakeMotion() {
    current.state = furby::MotionState::kIdle;
    current.homed = true;
  }

  furby::MotionStatus current;
  furby::Settings::Motion last_config;
  std::vector<int32_t> moves;
  std::vector<int32_t> jogs;
  uint32_t move_ms = 100;
  uint32_t remaining = 0;
  int homings = 0;
  int stops = 0;
  bool accept = true;
  bool docked = true;
};
