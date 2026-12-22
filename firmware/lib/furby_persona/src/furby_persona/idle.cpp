#include "furby_persona/idle.h"

#include <iterator>

namespace furby {
namespace {

// Mostly blinks; everything else would wear out its charm and the gearbox.
constexpr const char* kIdleAnimations[] = {"blink", "blink", "blink", "blink", "blink",
                                           "blink", "blink", "nod",   "shake", "yawn"};

}  // namespace

const char* IdleBehaviour::tick(Millis now, const Situation& situation) {
  if (stay_awake_.expired(now)) stay_awake_.cancel();
  const Millis sleep_after = static_cast<Millis>(config_.sleep_after_dark_s) * 1000;
  if (!asleep_ && !stay_awake_.armed() && situation.dark_for > 0 &&
      situation.dark_for >= sleep_after) {
    asleep_ = true;
    lying_down_ = true;
    getting_up_ = false;
  } else if (asleep_ && situation.dark_for == 0) {
    disturb(now);
  }
  if (!config_.idle_enabled) return nullptr;

  if (!situation.may_move) {
    next_.cancel();  // start with a full pause once it is allowed again
    return nullptr;
  }
  if (asleep_) {
    if (!lying_down_) return nullptr;
    lying_down_ = false;
    return "fall_asleep";
  }
  if (getting_up_) {
    getting_up_ = false;
    scheduleNext(now, situation);
    return "wake_up";
  }
  if (!next_.armed()) scheduleNext(now, situation);
  if (!next_.fire(now)) return nullptr;
  scheduleNext(now, situation);
  return kIdleAnimations[random_.between(0, std::size(kIdleAnimations) - 1)];
}

bool IdleBehaviour::disturb(Millis now) {
  next_.cancel();
  stay_awake_.arm(now, static_cast<Millis>(config_.sleep_after_dark_s) * 1000);
  if (!asleep_) return false;
  asleep_ = false;
  getting_up_ = !lying_down_;  // it never lay down, so there is nothing to get up from
  lying_down_ = false;
  return true;
}

void IdleBehaviour::scheduleNext(Millis now, const Situation& situation) {
  const auto low = static_cast<Millis>(config_.idle_min_s) * 1000;
  const auto high = static_cast<Millis>(config_.idle_max_s) * 1000;
  const float stretch = static_cast<float>(situation.slowdown) * (1 + 2 * situation.load);
  next_.arm(now, static_cast<Millis>(static_cast<float>(random_.between(low, high)) * stretch));
}

}  // namespace furby
