#include "furby_sense/button.h"

namespace furby {

const char* toString(Gesture gesture) {
  switch (gesture) {
    case Gesture::kNone:
      return "none";
    case Gesture::kPress:
      return "press";
    case Gesture::kShortPress:
      return "short_press";
    case Gesture::kLongPress:
      return "long_press";
    case Gesture::kMultiPress:
      return "multi_press";
    case Gesture::kStroke:
      return "stroke";
  }
  return "?";
}

bool Debouncer::update(Millis now, bool raw, Millis debounce) {
  if (!started_) {
    // The state at power-up is not an event.
    started_ = true;
    state_ = candidate_ = raw;
    candidate_since_ = now;
    return false;
  }
  if (raw != candidate_) {
    candidate_ = raw;
    candidate_since_ = now;
  }
  if (candidate_ == state_ || elapsed(now, candidate_since_) < debounce) return false;
  state_ = candidate_;
  return true;
}

Gesture Button::update(Millis now, bool closed) {
  if (debouncer_.update(now, closed, timing_.debounce)) {
    last_change_ = now;
    if (debouncer_.state()) return onPress(now);
    if (long_reported_) presses_ = 0;
    return Gesture::kNone;
  }

  if (debouncer_.state()) {
    if (!long_reported_ && !stroke_reported_ && presses_ == 1 &&
        elapsed(now, last_change_) >= timing_.long_press) {
      long_reported_ = true;
      return Gesture::kLongPress;
    }
    return Gesture::kNone;
  }

  if (presses_ > 0 && elapsed(now, last_change_) >= timing_.multi_gap) {
    reported_count_ = presses_;
    presses_ = 0;
    if (stroke_reported_) return Gesture::kNone;  // stroking on is still the same stroke
    return reported_count_ == 1 ? Gesture::kShortPress : Gesture::kMultiPress;
  }
  return Gesture::kNone;
}

Gesture Button::onPress(Millis now) {
  if (presses_ == 0) {
    first_press_ = now;
    long_reported_ = false;
    stroke_reported_ = false;
  }
  ++presses_;
  const bool stroke = timing_.stroke_count > 0 && presses_ >= timing_.stroke_count &&
                      elapsed(now, first_press_) <= timing_.stroke_window;
  if (stroke && !stroke_reported_) {
    stroke_reported_ = true;
    reported_count_ = presses_;
    return Gesture::kStroke;
  }
  return presses_ == 1 ? Gesture::kPress : Gesture::kNone;
}

}  // namespace furby
