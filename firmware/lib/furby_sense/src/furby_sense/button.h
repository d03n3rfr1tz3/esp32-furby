// Debouncing and gesture detection for one switch (F-20).
#pragma once

#include <cstdint>

#include "furby_core/time.h"

namespace furby {

enum class Gesture : uint8_t {
  kNone,
  kPress,       // contact closed; fires immediately, for push-to-talk and waking up
  kShortPress,  // released quickly, and no further press followed
  kLongPress,   // held; fires while still held
  kMultiPress,  // several short presses in a row
  kStroke,      // rapid repeated actuation, back switch only
};

const char* toString(Gesture gesture);

struct ButtonTiming {
  Millis debounce = 30;
  Millis long_press = 800;
  Millis multi_gap = 400;
  int stroke_count = 0;  // 0 disables stroke detection
  Millis stroke_window = 2000;
};

// Integrating debouncer: a change counts once the input has been stable for the debounce time.
class Debouncer {
 public:
  // Returns true when the debounced state changed.
  bool update(Millis now, bool raw, Millis debounce);
  bool state() const { return state_; }

 private:
  bool state_ = false;
  bool candidate_ = false;
  bool started_ = false;
  Millis candidate_since_ = 0;
};

class Button {
 public:
  void configure(const ButtonTiming& timing) { timing_ = timing; }

  // Feed the raw contact state regularly; at most one gesture results per call. `count()` is the
  // number of presses behind a kMultiPress or kStroke.
  Gesture update(Millis now, bool closed);
  bool pressed() const { return debouncer_.state(); }
  int count() const { return reported_count_; }

 private:
  Gesture onPress(Millis now);

  ButtonTiming timing_;
  Debouncer debouncer_;
  bool long_reported_ = false;
  bool stroke_reported_ = false;
  int presses_ = 0;
  int reported_count_ = 0;
  Millis first_press_ = 0;
  Millis last_change_ = 0;
};

}  // namespace furby
