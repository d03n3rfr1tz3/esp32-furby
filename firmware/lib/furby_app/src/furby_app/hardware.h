// What the behaviour layer needs from the board, apart from motor, audio and network streams.
#pragma once

#include <cstdint>
#include <optional>

#include "furby_core/time.h"
#include "furby_ir/codec.h"

namespace furby {

// One look at all inputs; polarity has already been dealt with.
struct Inputs {
  bool tummy = false;
  bool tongue = false;
  bool back = false;
  bool tilted = false;
  bool dock = false;
  float light = 0;          // 0 dark .. 1 bright
  float battery_volts = 0;  // at the divider's tap
};

struct SystemInfo {
  uint32_t uptime_s = 0;
  int wifi_dbm = 0;
  uint32_t free_heap = 0;
  uint32_t min_free_heap = 0;
  uint32_t min_free_stack = 0;  // of the tightest of our own tasks
  uint32_t wifi_reconnects = 0;
  uint32_t longest_loop_ms = 0;   // since resetPeaks()
  uint32_t longest_audio_us = 0;  // per block of 16 ms, since resetPeaks()
  bool microphone_works = false;
  bool speaker_works = false;
  const char* reset_reason = "";
};

class Hardware {
 public:
  virtual ~Hardware() = default;
  virtual Inputs readInputs() = 0;
  virtual void setEyes(float level) = 0;
  virtual bool sendIr(const IrFrame& frame) = 0;
  virtual std::optional<int> receiveIr() = 0;
  virtual LocalTime localTime() = 0;
  virtual SystemInfo systemInfo() = 0;
  virtual void resetPeaks() = 0;
  virtual void restart() = 0;
};

}  // namespace furby
