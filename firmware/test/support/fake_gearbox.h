// A Furby gearbox in software: motor, inertia, encoder disc and sync switch.
#pragma once

#include <cmath>

#include "furby_motion/hardware.h"

class FakeGearbox : public furby::MotorDriver, public furby::CamSensor {
 public:
  // --- knobs ------------------------------------------------------------------------------
  int steps_per_rev = 416;
  int sync_width = 12;        // steps for which the switch stays closed
  float steps_per_ms = 0.4f;  // at full running speed
  float coast_decay = 0.90f;  // speed kept per millisecond without drive
  float brake_decay = 0.50f;
  bool blocked = false;  // someone holds the gearbox
  bool encoder_dead = false;
  bool sync_dead = false;
  int sync_bounces = 0;  // extra closures when the switch opens

  // --- MotorDriver ------------------------------------------------------------------------
  void drive(furby::Direction direction, uint8_t duty) override {
    if (driven && direction != direction_ && std::fabs(speed) > 0.05f) ++shoot_throughs;
    driven = true;
    braking = false;
    direction_ = direction;
    last_duty = duty;
  }
  void coast() override { driven = braking = false; }
  void brake() override {
    driven = false;
    braking = true;
  }

  // --- CamSensor --------------------------------------------------------------------------
  Reading read() override { return reading; }

  // --- physics ----------------------------------------------------------------------------
  void step() {
    const float wanted = driven ? steps_per_ms * static_cast<float>(direction_) : 0.0f;
    if (blocked) {
      speed = 0;
    } else if (driven) {
      speed += (wanted - speed) * 0.2f;
    } else {
      speed *= braking ? brake_decay : coast_decay;
    }
    if (driven) ++run_ms;
    angle += speed;
    const int now_at = static_cast<int>(std::floor(angle));
    while (at != now_at) {
      const int dir = now_at > at ? 1 : -1;
      at += dir;
      if (!encoder_dead) ++reading.edges;
      const bool closed = !sync_dead && position() < sync_width;
      if (closed && !reading.sync_closed) close();
      if (!closed && reading.sync_closed) {
        for (int i = 0; i < sync_bounces; ++i) close();
      }
      reading.sync_closed = closed;
    }
  }

  // True cam position; 0 is where the switch closes when running forward.
  int position() const { return ((at % steps_per_rev) + steps_per_rev) % steps_per_rev; }
  void place(int step) {
    angle = static_cast<float>(step) + 0.5f;
    at = step;
    reading.sync_closed = position() < sync_width;
  }

  Reading reading;
  bool driven = false;
  bool braking = false;
  float speed = 0;
  float angle = 0.5f;
  int at = 0;
  int run_ms = 0;
  int shoot_throughs = 0;
  uint8_t last_duty = 0;

 private:
  void close() {
    ++reading.sync_count;
    reading.edges_at_sync = reading.edges;
  }
  furby::Direction direction_ = furby::Direction::kForward;
};
