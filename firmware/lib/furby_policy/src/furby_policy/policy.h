// The one place that decides what the Furby may do right now (F-45, F-71). Every output path asks
// here; nothing else in the firmware looks at the clock.
#pragma once

#include <cstdint>
#include <optional>

#include "furby_config/settings.h"
#include "furby_core/time.h"

namespace furby {

// Why something wants to happen.
enum class Occasion : uint8_t {
  kUnprompted,  // idle behaviour, announcements
  kDirect,      // someone touched it or asked a question
  kAlarm,       // fire, water, intruder
};

struct Verdict {
  bool speech = false;
  bool motor = false;
  int volume_pct = 0;
  float eyes = 0;  // brightness limit, 0..1
};

class Policy {
 public:
  void configure(const Settings& settings);

  // Call regularly with the current circumstances; decide() answers for them.
  void update(Millis now, const LocalTime& time, bool docked);
  Verdict decide(Occasion occasion) const;

  // Whether the schedule allows speaking unprompted, leaving the ration aside.
  bool speechHours() const;
  // Undocked, unprompted speech is rationed. Report every one that was let through.
  void unpromptedSpeechStarted() { last_unprompted_.arm(now_, unprompted_gap_); }
  // Idle movements are spread out by this factor.
  int idleFactor() const { return docked_ ? 1 : quiet_.undocked_idle_factor; }

  // A volume set by hand holds until the schedule reaches its next step.
  void setVolume(int percent);
  int volume() const;

 private:
  bool inWindow(int32_t from, int32_t to, bool when_unknown) const;
  int scheduledVolume() const;

  Settings::Quiet quiet_;
  Settings::Eyes eyes_;
  Settings::Audio audio_;
  Millis unprompted_gap_ = 0;
  Millis now_ = 0;
  LocalTime time_;
  bool docked_ = true;
  Timer last_unprompted_;
  std::optional<int> manual_volume_;
  int manual_replaces_ = 0;  // the scheduled volume it was set against
};

}  // namespace furby
