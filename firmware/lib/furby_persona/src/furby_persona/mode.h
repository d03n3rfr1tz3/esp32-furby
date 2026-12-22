// The three personalities and how they show (F-50, F-44).
#pragma once

#include <cstdint>
#include <optional>

#include "furby_assist/assist_types.h"
#include "furby_eyes/eyes.h"

namespace furby {

enum class Mode : uint8_t { kNormal, kCute, kEvil };
inline constexpr Mode kModes[] = {Mode::kNormal, Mode::kCute, Mode::kEvil};

const char* toString(Mode mode);
std::optional<Mode> modeFromString(const char* name);
constexpr Mode nextMode(Mode mode) {
  return mode == Mode::kEvil ? Mode::kNormal : static_cast<Mode>(static_cast<int>(mode) + 1);
}

// One row per mode: what the eyes do at rest and in every state of a conversation. Evil eyes are
// lit all the time, so there a short flicker marks the moment it starts to listen.
struct EyeTable {
  EyePattern rest;
  EyePattern listening;
  EyePattern thinking;
  EyePattern speaking;
  EyePattern error;
  bool flicker_on_listening;
};
const EyeTable& eyeTable(Mode mode);
EyePattern eyePatternFor(const EyeTable& table, AssistState state);

}  // namespace furby
