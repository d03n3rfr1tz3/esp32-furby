// A board without any electronics.
#pragma once

#include <optional>
#include <vector>

#include "furby_app/hardware.h"

class FakeHardware : public furby::Hardware {
 public:
  furby::Inputs readInputs() override { return inputs; }
  void setEyes(float level) override { eyes = level; }
  bool sendIr(const furby::IrFrame& frame) override {
    sent_ir.push_back(frame);
    return true;
  }
  std::optional<int> receiveIr() override {
    const auto result = incoming_ir;
    incoming_ir.reset();
    return result;
  }
  furby::LocalTime localTime() override { return time; }
  furby::SystemInfo systemInfo() override { return system; }
  void resetPeaks() override { system.longest_loop_ms = 0; }
  void restart() override { ++restarts; }

  void setTime(int hour, int minute = 0) {
    time.valid = true;
    time.minute_of_day = hour * 60 + minute;
    time.epoch = 1800000000;
  }

  furby::Inputs inputs;
  float eyes = -1;
  std::vector<furby::IrFrame> sent_ir;
  std::optional<int> incoming_ir;
  furby::LocalTime time;
  furby::SystemInfo system;
  int restarts = 0;
};
