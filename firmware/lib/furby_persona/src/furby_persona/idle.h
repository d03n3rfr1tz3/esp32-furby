// What the Furby does when nobody wants anything from it (F-52): small movements at irregular
// intervals, and sleep when it is dark.
#pragma once

#include <cstdint>

#include "furby_config/settings.h"
#include "furby_core/random.h"
#include "furby_core/time.h"

namespace furby {

class IdleBehaviour {
 public:
  explicit IdleBehaviour(uint32_t seed) : random_(seed) {}
  void configure(const Settings::Behaviour& config) { config_ = config; }

  struct Situation {
    bool may_move = false;  // quiet hours, assistant and running animations allow it
    Millis dark_for = 0;    // 0 while it is bright
    int slowdown = 1;       // stretches the pauses when undocked
    float load = 0;         // share of the motor budget already used
  };
  // The animation to play now, or null.
  const char* tick(Millis now, const Situation& situation);

  // Something happened: touch, speech, a sudden change of light. Wakes the Furby up; returns
  // true if it was asleep.
  bool disturb(Millis now);
  bool asleep() const { return asleep_; }

 private:
  void scheduleNext(Millis now, const Situation& situation);

  Settings::Behaviour config_;
  Random random_;
  Timer next_;
  bool asleep_ = false;
  bool lying_down_ = false;  // asleep, but could not move into the pose yet
  Timer get_up_;             // a moment after whatever woke it, so as not to cut that short
  Timer stay_awake_;
};

}  // namespace furby
