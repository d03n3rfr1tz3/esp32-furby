#include "furby_pose/sequencer.h"

#include <algorithm>

namespace furby {
namespace {

constexpr Millis kFastestMouthMs = 120;
constexpr Millis kSlowestMouthMs = 3000;
constexpr float kAudible = 0.01f;
constexpr float kTalkBudgetShare = 0.9f;  // leave the rest for reactions

}  // namespace

bool Sequencer::play(const std::string& name, AnimationPriority priority) {
  if (playing_ && priority < priority_) return false;
  const Animation* animation = library_.find(name);
  if (animation == nullptr) return false;
  const bool any_calibrated =
      std::any_of(animation->frames.begin(), animation->frames.end(),
                  [&](const Keyframe& frame) { return poses_.calibrated(frame.pose); });
  if (!any_calibrated) return false;
  animation_ = *animation;
  priority_ = priority;
  playing_ = true;
  moving_ = false;
  holding_ = false;
  frame_ = 0;
  round_ = 0;
  hold_.cancel();
  return true;
}

void Sequencer::stop() {
  if (playing_ && moving_) motion_.stop();
  playing_ = false;
}

void Sequencer::tick(Millis now) {
  now_ = now;
  if (!playing_) return;
  if (moving_) {
    const MotionState state = motion_.status().state;
    if (state == MotionState::kMoving) return;
    if (state != MotionState::kIdle) {
      playing_ = false;  // fault, homing or disabled: this animation is over
      return;
    }
    moving_ = false;
    holding_ = true;
    hold_.arm(now, animation_.frames[frame_].hold);
  }
  if (holding_) {
    if (!hold_.fire(now)) return;
    holding_ = false;
    ++frame_;
  }
  nextFrame();
}

void Sequencer::nextFrame() {
  for (;;) {
    if (frame_ >= animation_.frames.size()) {
      frame_ = 0;
      if (++round_ >= animation_.repeat) {
        playing_ = false;
        return;
      }
    }
    if (const auto step = poses_.step(animation_.frames[frame_].pose)) {
      if (motion_.moveTo(*step)) {
        moving_ = true;
      } else {
        playing_ = false;  // not homed or out of budget
      }
      return;
    }
    ++frame_;  // uncalibrated
  }
}

void TalkAnimator::tick(Millis now, bool speaking, float loudness) {
  if (!speaking) {
    if (active_ && open_) move(now, false);
    active_ = false;
    average_ = 0;
    return;
  }
  active_ = true;
  // Compare against the running average, so quiet and loud voices both move the mouth.
  average_ += (loudness - average_) * 0.05f;
  const bool want_open = loudness > kAudible && loudness > average_;
  if (want_open == open_) return;

  const float load = motion_.status().load;
  if (want_open && load >= kTalkBudgetShare) return;
  const float stretch = load * load;
  const Millis pause =
      kFastestMouthMs +
      static_cast<Millis>(stretch * static_cast<float>(kSlowestMouthMs - kFastestMouthMs));
  if (elapsed(now, last_move_) < pause) return;
  move(now, want_open);
}

void TalkAnimator::yield() {
  active_ = open_ = false;
  average_ = 0;
}

void TalkAnimator::move(Millis now, bool open) {
  const auto step = poses_.step(open ? "mouth_open" : "mouth_closed");
  if (!step.has_value()) return;
  if (motion_.moveTo(*step)) {
    open_ = open;
    last_move_ = now;
  }
}

}  // namespace furby
