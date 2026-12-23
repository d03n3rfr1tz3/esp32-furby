// Decides whether to come up normally or in safe mode (F-70).
#pragma once

#include <cstdint>

#include "furby_core/time.h"

namespace furby {

// Every start counts as failed until the firmware has proven itself, so any kind of early death
// (panic, watchdog, brownout, a hang ended by pulling the plug) leads to safe mode eventually.
class BootGuard {
 public:
  static constexpr uint32_t kMaxFailedStarts = 4;
  static constexpr Millis kHealthyAfterMs = 60000;

  // `failed_starts` is the persisted counter. The caller stores `counter()` right away.
  explicit BootGuard(uint32_t failed_starts)
      : counter_(failed_starts + 1), safe_mode_(failed_starts >= kMaxFailedStarts) {}

  bool safeMode() const { return safe_mode_; }
  uint32_t counter() const { return counter_; }

  // True once, when the counter has been cleared and must be stored again.
  bool tick(Millis uptime) {
    if (counter_ == 0 || uptime < kHealthyAfterMs) return false;
    counter_ = 0;
    return true;
  }

 private:
  uint32_t counter_;
  bool safe_mode_;
};

}  // namespace furby
