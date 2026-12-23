// What the behaviour layer and the voice satellite tell each other.
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "furby_core/mailbox.h"

namespace furby {

enum class AssistState : uint8_t {
  kOffline,     // Home Assistant is not connected
  kIdle,        // connected; also while waiting for the wake word
  kListening,   // someone is being recorded
  kThinking,    // the pipeline works on it
  kSpeaking,    // the answer is playing
  kAnnouncing,  // something Home Assistant wants to say
};

const char* toString(AssistState state);

struct AssistEvent {
  enum class Kind : uint8_t { kState, kError, kTimerFinished };
  Kind kind = Kind::kState;
  AssistState state = AssistState::kOffline;  // kState
  std::string text;                           // kError: the code
};

// Crosses the task boundary. The behaviour task calls the first group, the network task the rest.
class AssistPort {
 public:
  void pressToTalk() { talk_ = true; }
  // Ends whatever is being said and tells Home Assistant it was played, so that the next
  // announcement gets through.
  void interrupt() { interrupt_ = true; }
  void setWakeWordWanted(bool wanted) { wake_wanted_ = wanted; }
  // Home Assistant ends the current run without a word when it switches pipelines.
  void renewWakeWord() { renew_ = true; }
  void setAnnouncementsAllowed(bool allowed) { announcements_allowed_ = allowed; }
  std::optional<AssistEvent> nextEvent() { return events_.pop(); }
  AssistState state() const { return state_; }
  bool wakeWordActive() const { return wake_active_; }

  bool takeTalk() { return talk_.exchange(false); }
  bool takeInterrupt() { return interrupt_.exchange(false); }
  bool takeRenewal() { return renew_.exchange(false); }
  bool wakeWordWanted() const { return wake_wanted_; }
  bool announcementsAllowed() const { return announcements_allowed_; }
  void setWakeWordActive(bool active) { wake_active_ = active; }
  void setState(AssistState state) {
    if (state_.exchange(state) == state) return;
    events_.push({AssistEvent::Kind::kState, state, {}});
  }
  void report(AssistEvent::Kind kind, std::string text = {}) {
    events_.push({kind, state_, std::move(text)});
  }

 private:
  std::atomic<bool> talk_{false};
  std::atomic<bool> interrupt_{false};
  std::atomic<bool> wake_wanted_{false};
  std::atomic<bool> renew_{false};
  std::atomic<bool> announcements_allowed_{false};
  std::atomic<bool> wake_active_{false};
  std::atomic<AssistState> state_{AssistState::kOffline};
  Mailbox<AssistEvent, 16> events_;
};

}  // namespace furby
