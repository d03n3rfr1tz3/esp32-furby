// Keeps the WiFi connection alive with escalating means (F-01).
//
// Two networks are tried in turn. When neither works for a while the radio is reset, and as a
// last resort the device restarts — but only if this boot has had a connection before. Without
// one the network is simply absent, and a Furby that reboots every half hour helps nobody.
#pragma once

#include <cstdint>

#include "furby_core/time.h"

namespace furby {

class LinkSupervisor {
 public:
  enum class Action : uint8_t { kNone, kConnect, kResetRadio, kRestart };

  static constexpr Millis kAttemptMs = 15000;
  static constexpr Millis kLongPauseMs = 60000;
  static constexpr int kAttemptsPerReset = 6;
  static constexpr Millis kRestartAfterMs = 30 * 60 * 1000;

  explicit LinkSupervisor(int networks) : networks_(networks) {}

  Action tick(Millis now, bool connected);
  int network() const { return network_; }  // which one kConnect refers to
  uint32_t reconnects() const { return reconnects_; }

 private:
  int networks_;
  int network_ = 0;
  int attempts_ = 0;
  bool was_connected_ = false;
  bool ever_connected_ = false;
  bool started_ = false;
  uint32_t reconnects_ = 0;
  Millis lost_at_ = 0;
  Timer next_attempt_;
};

}  // namespace furby
