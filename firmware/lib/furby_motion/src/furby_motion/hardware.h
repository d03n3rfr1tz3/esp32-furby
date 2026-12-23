// What the motion controller needs from the board.
#pragma once

#include <cstdint>

namespace furby {

enum class Direction : int8_t { kForward = 1, kBackward = -1 };

constexpr Direction opposite(Direction d) {
  return d == Direction::kForward ? Direction::kBackward : Direction::kForward;
}

class MotorDriver {
 public:
  virtual ~MotorDriver() = default;
  virtual void drive(Direction direction, uint8_t duty) = 0;
  virtual void coast() = 0;
  virtual void brake() = 0;
};

// Counters are free-running and only ever grow; the controller works on differences.
class CamSensor {
 public:
  virtual ~CamSensor() = default;
  struct Reading {
    uint32_t edges = 0;          // encoder state changes so far
    uint32_t sync_count = 0;     // how often the sync switch closed
    uint32_t edges_at_sync = 0;  // `edges` at the latest of those
    bool sync_closed = false;
  };
  virtual Reading read() = 0;
};

}  // namespace furby
