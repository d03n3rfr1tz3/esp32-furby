#include "furby_persona/mode.h"

#include <cstring>

namespace furby {
namespace {

using P = EyePattern;
constexpr EyeTable kEyes[] = {
    // rest, listening, thinking, speaking, error, flicker_on_listening
    /* normal */ {P::kOff, P::kSteady, P::kSlowPulse, P::kDoubleBlink, P::kFastBlink, false},
    /* cute   */ {P::kOff, P::kSteady, P::kSlowPulse, P::kDoubleBlink, P::kFastBlink, false},
    /* evil   */ {P::kSteady, P::kSteady, P::kSlowPulse, P::kDoubleBlink, P::kFastBlink, true},
};

}  // namespace

const char* toString(Mode mode) {
  switch (mode) {
    case Mode::kNormal:
      return "normal";
    case Mode::kCute:
      return "cute";
    case Mode::kEvil:
      return "evil";
  }
  return "";
}

std::optional<Mode> modeFromString(const char* name) {
  if (name == nullptr) return std::nullopt;
  for (const Mode mode : kModes) {
    if (std::strcmp(name, toString(mode)) == 0) return mode;
  }
  return std::nullopt;
}

const EyeTable& eyeTable(Mode mode) { return kEyes[static_cast<int>(mode)]; }

EyePattern eyePatternFor(const EyeTable& table, AssistState state) {
  switch (state) {
    case AssistState::kListening:
      return table.listening;
    case AssistState::kThinking:
      return table.thinking;
    case AssistState::kSpeaking:
    case AssistState::kAnnouncing:
      return table.speaking;
    default:
      return table.rest;
  }
}

}  // namespace furby
