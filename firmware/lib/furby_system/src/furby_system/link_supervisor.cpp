#include "furby_system/link_supervisor.h"

namespace furby {

LinkSupervisor::Action LinkSupervisor::tick(Millis now, bool connected) {
  if (networks_ == 0) return Action::kNone;
  if (connected) {
    if (!was_connected_ && ever_connected_) ++reconnects_;
    was_connected_ = ever_connected_ = started_ = true;
    attempts_ = 0;
    next_attempt_.cancel();
    return Action::kNone;
  }
  if (was_connected_) {
    // Just lost: give the network that worked the first chance to come back.
    was_connected_ = false;
    lost_at_ = now;
    next_attempt_.arm(now, 0);
  }
  if (!started_) {
    started_ = true;
    lost_at_ = now;
    next_attempt_.arm(now, 0);
  }
  if (ever_connected_ && elapsed(now, lost_at_) >= kRestartAfterMs) return Action::kRestart;
  if (!next_attempt_.fire(now)) return Action::kNone;

  if (attempts_ >= kAttemptsPerReset) {
    attempts_ = 0;
    next_attempt_.arm(now, kLongPauseMs);
    return Action::kResetRadio;
  }
  if (attempts_ > 0) network_ = (network_ + 1) % networks_;
  ++attempts_;
  next_attempt_.arm(now, kAttemptMs);
  return Action::kConnect;
}

}  // namespace furby
