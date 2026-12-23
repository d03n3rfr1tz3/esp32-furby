// The behaviour layer's view of the board and the system.
#pragma once

#include <algorithm>

#include "furby_app/hardware.h"
#include "hal/board.h"
#include "platform/network.h"

class Device : public furby::Hardware {
 public:
  Device(Board& board, const Network& network) : board_(board), network_(network) {}
  void begin(const furby::Settings::Pins& pins) { pins_ = pins; }
  void noteLoopTime(uint32_t ms) { longest_loop_ms_ = std::max(longest_loop_ms_, ms); }

  furby::Inputs readInputs() override;
  void setEyes(float level) override { board_.setEyes(level); }
  bool sendIr(const furby::IrFrame& frame) override { return board_.sendIr(frame); }
  std::optional<int> receiveIr() override { return board_.receiveIr(); }
  furby::LocalTime localTime() override { return Network::localTime(); }
  furby::SystemInfo systemInfo() override;
  void resetPeaks() override;
  void restart() override;

 private:
  Board& board_;
  const Network& network_;
  furby::Settings::Pins pins_;
  uint32_t longest_loop_ms_ = 0;
};
