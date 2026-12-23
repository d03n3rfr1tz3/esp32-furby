// Lets the behaviour task command a controller that ticks in the motion task.
#pragma once

#include <mutex>

#include "furby_motion/motion_controller.h"

namespace furby {

// What the layers above see of the motor.
class MotionPort {
 public:
  virtual ~MotionPort() = default;
  virtual bool home() = 0;
  virtual bool moveTo(int32_t step) = 0;
  virtual bool jog(int32_t steps) = 0;
  virtual void stop() = 0;
  virtual void setDocked(bool docked) = 0;
  virtual void configure(const Settings::Motion& config) = 0;
  virtual MotionStatus status() const = 0;
};

class SharedMotion : public MotionPort {
  template <typename F>
  auto locked(F&& action) {
    const std::scoped_lock lock(mutex_);
    return action(controller_);
  }

 public:
  explicit SharedMotion(MotionController& controller) : controller_(controller) {}

  void tick(Millis now) {
    locked([&](MotionController& c) { c.tick(now); });
  }

  bool home() override {
    return locked([](MotionController& c) { return c.home(); });
  }
  bool moveTo(int32_t step) override {
    return locked([=](MotionController& c) { return c.moveTo(step); });
  }
  bool jog(int32_t steps) override {
    return locked([=](MotionController& c) { return c.jog(steps); });
  }
  void stop() override {
    locked([](MotionController& c) { c.stop(); });
  }
  void setDocked(bool docked) override {
    locked([=](MotionController& c) { c.setDocked(docked); });
  }
  void configure(const Settings::Motion& config) override {
    locked([&](MotionController& c) { c.configure(config); });
  }
  MotionStatus status() const override {
    const std::scoped_lock lock(mutex_);
    return controller_.status();
  }

 private:
  MotionController& controller_;
  mutable std::mutex mutex_;
};

}  // namespace furby
