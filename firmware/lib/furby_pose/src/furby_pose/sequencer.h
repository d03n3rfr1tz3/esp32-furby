// Plays animations and moves the mouth, one keyframe at a time (F-11, F-12).
#pragma once

#include <cstdint>
#include <string>

#include "furby_core/time.h"
#include "furby_motion/shared_motion.h"
#include "furby_pose/animations.h"
#include "furby_pose/poses.h"

namespace furby {

// Higher values pre-empt lower ones; equal ones replace each other.
enum class AnimationPriority : uint8_t { kIdle, kReaction, kAssistant, kCommand };

class Sequencer {
 public:
  Sequencer(MotionPort& motion, const PoseTable& poses, const AnimationLibrary& library)
      : motion_(motion), poses_(poses), library_(library) {}

  // False when the name is unknown, something more important is playing, or no pose of the
  // animation is calibrated.
  bool play(const std::string& name, AnimationPriority priority);
  void stop();
  void tick(Millis now);

  bool playing() const { return playing_; }
  const std::string& current() const { return animation_.name; }

 private:
  void nextFrame();

  MotionPort& motion_;
  const PoseTable& poses_;
  const AnimationLibrary& library_;

  Animation animation_;  // a copy: the library may be edited while this plays
  AnimationPriority priority_ = AnimationPriority::kIdle;
  bool playing_ = false;
  bool moving_ = false;
  bool holding_ = false;
  size_t frame_ = 0;
  int round_ = 0;
  Millis now_ = 0;
  Timer hold_;
};

// Follows the loudness of outgoing speech with the mouth. Movement thins out as the motor budget
// fills up, so a long answer ends with a sluggish mouth instead of an exhausted motor.
class TalkAnimator {
 public:
  TalkAnimator(MotionPort& motion, const PoseTable& poses) : motion_(motion), poses_(poses) {}

  // `loudness` is the current envelope of the audible output, 0..1. Silence closes the mouth.
  void tick(Millis now, bool speaking, float loudness);
  // An animation takes over the shaft: forget about the mouth without moving it.
  void yield();
  bool active() const { return active_; }

 private:
  void move(Millis now, bool open);

  MotionPort& motion_;
  const PoseTable& poses_;
  bool active_ = false;
  bool open_ = false;
  float average_ = 0;
  Millis last_move_ = 0;
};

}  // namespace furby
