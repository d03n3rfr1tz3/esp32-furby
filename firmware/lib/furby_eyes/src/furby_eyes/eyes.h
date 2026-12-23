// Eye patterns: one red channel that speaks in time, not in colour (F-22, HW-D8).
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "furby_core/time.h"

namespace furby {

enum class EyePattern : uint8_t { kOff, kSteady, kSlowPulse, kFastBlink, kDoubleBlink };

const char* toString(EyePattern pattern);
std::optional<EyePattern> eyePatternFromString(const char* name);

// Several parts of the firmware want the eyes at once. The highest active layer wins.
enum class EyeLayer : uint8_t {
  kRest,       // what the personality shows by default, or what was switched by hand
  kAssistant,  // listening, thinking, speaking
  kReaction,   // short effects and error signals
};

class Eyes {
 public:
  // Without usable PWM the output is only ever 0 or 1.
  void configure(bool dimmable) { dimmable_ = dimmable; }

  void set(EyeLayer layer, EyePattern pattern);
  void setFor(EyeLayer layer, EyePattern pattern, Millis now, Millis duration);
  void clear(EyeLayer layer);

  EyePattern pattern() const { return *slots_[static_cast<int>(activeLayer())].pattern; }
  EyeLayer activeLayer() const;
  // Output level 0..1 at this moment, scaled to `ceiling` (the quiet-hours limit).
  float level(Millis now, float ceiling);

 private:
  static constexpr int kLayers = 3;
  struct Slot {
    std::optional<EyePattern> pattern;
    Timer expiry;
  };
  Slot slots_[kLayers] = {{EyePattern::kOff, {}}, {}, {}};  // the lowest is never empty
  EyePattern shown_ = EyePattern::kOff;
  Millis shown_since_ = 0;
  bool dimmable_ = false;
};

}  // namespace furby
