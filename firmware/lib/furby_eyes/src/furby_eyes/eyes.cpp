#include "furby_eyes/eyes.h"

#include <cmath>
#include <cstring>

namespace furby {
namespace {

constexpr Millis kPulsePeriodMs = 2400;
constexpr Millis kBlinkPeriodMs = 240;
constexpr Millis kDoubleBlinkPeriodMs = 1200;
constexpr float kPi = 3.14159265f;

float patternLevel(EyePattern pattern, Millis t, bool dimmable) {
  switch (pattern) {
    case EyePattern::kOff:
      return 0;
    case EyePattern::kSteady:
      return 1;
    case EyePattern::kSlowPulse: {
      const Millis phase = t % kPulsePeriodMs;
      if (!dimmable) return phase < kPulsePeriodMs / 2 ? 1.0f : 0.0f;
      const float angle = 2 * kPi * static_cast<float>(phase) / static_cast<float>(kPulsePeriodMs);
      const float wave = (1 + std::cos(angle)) / 2;
      return wave * wave;  // the eye is more sensitive to the dark end
    }
    case EyePattern::kFastBlink:
      return t % kBlinkPeriodMs < kBlinkPeriodMs / 2 ? 1.0f : 0.0f;
    case EyePattern::kDoubleBlink: {
      const Millis phase = t % kDoubleBlinkPeriodMs;
      return phase < 150 || (phase >= 300 && phase < 450) ? 1.0f : 0.0f;
    }
  }
  return 0;
}

}  // namespace

const char* toString(EyePattern pattern) {
  switch (pattern) {
    case EyePattern::kOff:
      return "off";
    case EyePattern::kSteady:
      return "steady";
    case EyePattern::kSlowPulse:
      return "slow_pulse";
    case EyePattern::kFastBlink:
      return "fast_blink";
    case EyePattern::kDoubleBlink:
      return "double_blink";
  }
  return "?";
}

std::optional<EyePattern> eyePatternFromString(const char* name) {
  if (name == nullptr) return std::nullopt;
  for (const EyePattern pattern : {EyePattern::kOff, EyePattern::kSteady, EyePattern::kSlowPulse,
                                   EyePattern::kFastBlink, EyePattern::kDoubleBlink}) {
    if (std::strcmp(name, toString(pattern)) == 0) return pattern;
  }
  return std::nullopt;
}

void Eyes::set(EyeLayer layer, EyePattern pattern) {
  Slot& slot = slots_[static_cast<int>(layer)];
  slot.pattern = pattern;
  slot.expiry.cancel();
}

void Eyes::setFor(EyeLayer layer, EyePattern pattern, Millis now, Millis duration) {
  set(layer, pattern);
  slots_[static_cast<int>(layer)].expiry.arm(now, duration);
}

void Eyes::clear(EyeLayer layer) {
  if (layer == EyeLayer::kRest) {
    set(layer, EyePattern::kOff);
    return;
  }
  Slot& slot = slots_[static_cast<int>(layer)];
  slot.pattern.reset();
  slot.expiry.cancel();
}

EyeLayer Eyes::activeLayer() const {
  for (int i = kLayers - 1; i > 0; --i) {
    if (slots_[i].pattern.has_value()) return static_cast<EyeLayer>(i);
  }
  return EyeLayer::kRest;
}

float Eyes::level(Millis now, float ceiling) {
  for (Slot& slot : slots_) {
    if (slot.expiry.fire(now)) slot.pattern.reset();
  }
  const EyePattern wanted = pattern();
  if (wanted != shown_) {
    shown_ = wanted;
    shown_since_ = now;
  }
  const float level = patternLevel(shown_, elapsed(now, shown_since_), dimmable_);
  if (!dimmable_) return ceiling >= 0.5f ? level : 0.0f;
  return level * ceiling;
}

}  // namespace furby
