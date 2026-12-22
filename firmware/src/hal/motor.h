// The TB6612 bridge and the two cam position sensors (F-10).
#pragma once

#include "furby_config/settings.h"
#include "furby_motion/hardware.h"

class Tb6612Motor : public furby::MotorDriver {
 public:
  // Puts every motor pin into its resting state; nothing moves until drive().
  void begin(const furby::Settings& settings);

  void drive(furby::Direction direction, uint8_t duty) override;
  void coast() override;
  void brake() override;

 private:
  void apply(bool in1, bool in2, uint32_t duty, bool powered);
  furby::Settings::Pins pins_;
  bool ready_ = false;
};

// Counts encoder edges and latches the position of every sync closure in interrupts, so that
// neither depends on how busy the processor is. There can be only one instance.
class CamInterrupts : public furby::CamSensor {
 public:
  void begin(const furby::Settings& settings);
  Reading read() override;
};

// Runs `tick` every millisecond with high priority, supervised by the task watchdog.
void startMotionTask(void (*tick)(uint32_t now_ms));
