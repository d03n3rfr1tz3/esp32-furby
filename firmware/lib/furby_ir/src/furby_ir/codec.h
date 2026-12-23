// The Furby infrared protocol (docs/FSD.md §3.3, Appendix A3).
//
// A frame is a start bit and eight data bits, least significant first. The low nibble of the byte
// is the message number, the high nibble its inverse. A `1` is two pulses, a `0` one pulse
// followed by a long gap, so a frame is fully determined by its number.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "furby_config/settings.h"

namespace furby {

inline constexpr int kIrMessages = 16;
inline constexpr int kIrRepeats = 6;
inline constexpr uint32_t kIrRepeatPauseMs = 83;
inline constexpr size_t kIrMaxPulses = 18;

const char* irMessageName(int number);
std::optional<int> irMessageFromName(const char* name);

struct IrPulse {
  uint16_t mark_us = 0;
  uint16_t gap_us = 0;  // 0 after the last mark: the receiver sees silence
};

struct IrFrame {
  std::array<IrPulse, kIrMaxPulses> pulses{};
  size_t count = 0;
};

IrFrame encodeIr(int number, const Settings::Ir& timing);

inline constexpr size_t kIrCapture = 64;  // more pulses than that are not looked at

// Decodes a capture that may contain noise before the frame and glitches in it. Anything whose
// checksum does not hold is not a Furby.
std::optional<int> decodeIr(const IrPulse* pulses, size_t count, const Settings::Ir& timing);

// A transmitter repeats every frame six times; one message must not become six events.
class IrDeduplicator {
 public:
  bool isNew(int number, uint32_t now_ms);

 private:
  int last_ = -1;
  uint32_t last_at_ = 0;
};

}  // namespace furby
