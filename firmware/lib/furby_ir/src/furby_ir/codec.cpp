#include "furby_ir/codec.h"

#include <cstring>

namespace furby {
namespace {

constexpr int kFrameBits = 9;
constexpr uint32_t kSameMessageMs = 400;

constexpr const char* kNames[kIrMessages] = {
    "hello3",   "hello1",  "unknown2", "hello2",   "party1", "party2", "dance1", "dance2",
    "unknown8", "me_sing", "joke",     "you_sing", "hide2",  "hide1",  "yawn",   "sleep"};

constexpr uint8_t messageByte(int number) {
  return static_cast<uint8_t>(((~number & 0x0F) << 4) | (number & 0x0F));
}

// Reads one frame starting at `pulses[0]`, or nothing if it is not one.
std::optional<int> decodeAt(const IrPulse* pulses, size_t count, const Settings::Ir& timing) {
  const auto isLong = [&](size_t i) {
    return i + 1 >= count || pulses[i].gap_us == 0 || pulses[i].gap_us > timing.gap_threshold_us;
  };
  uint16_t bits = 0;
  size_t i = 0;
  for (int bit = 0; bit < kFrameBits; ++bit) {
    if (i >= count) return std::nullopt;
    if (isLong(i)) {
      // A single pulse is a 0. The start bit is always a 1.
      if (bit == 0) return std::nullopt;
      i += 1;
    } else {
      bits |= static_cast<uint16_t>(1u << bit);
      i += 2;
      // The gap inside a 1 was short; the one behind it must be short as well, unless the frame
      // ends here.
      if (bit < kFrameBits - 1 && isLong(i - 1)) return std::nullopt;
    }
  }
  if (i > count) return std::nullopt;
  const uint8_t byte = static_cast<uint8_t>(bits >> 1);
  const int number = byte & 0x0F;
  if (byte != messageByte(number)) return std::nullopt;
  return number;
}

}  // namespace

const char* irMessageName(int number) {
  return number >= 0 && number < kIrMessages ? kNames[number] : "invalid";
}

std::optional<int> irMessageFromName(const char* name) {
  if (name == nullptr) return std::nullopt;
  for (int i = 0; i < kIrMessages; ++i) {
    if (std::strcmp(name, kNames[i]) == 0) return i;
  }
  return std::nullopt;
}

IrFrame encodeIr(int number, const Settings::Ir& timing) {
  IrFrame frame;
  const auto mark = static_cast<uint16_t>(timing.mark_us);
  const auto short_gap = static_cast<uint16_t>(timing.short_gap_us);
  const auto long_gap = static_cast<uint16_t>(timing.long_gap_us);
  const uint16_t bits = static_cast<uint16_t>((messageByte(number & 0x0F) << 1) | 1);
  for (int bit = 0; bit < kFrameBits; ++bit) {
    if ((bits >> bit & 1) != 0) {
      frame.pulses[frame.count++] = {mark, short_gap};
      frame.pulses[frame.count++] = {mark, short_gap};
    } else {
      frame.pulses[frame.count++] = {mark, long_gap};
    }
  }
  frame.pulses[frame.count - 1].gap_us = 0;
  return frame;
}

std::optional<int> decodeIr(const IrPulse* pulses, size_t count, const Settings::Ir& timing) {
  for (size_t start = 0; start < count; ++start) {
    if (const auto number = decodeAt(pulses + start, count - start, timing)) return number;
  }
  return std::nullopt;
}

bool IrDeduplicator::isNew(int number, uint32_t now_ms) {
  const bool repeated = number == last_ && now_ms - last_at_ < kSameMessageMs;
  last_ = number;
  last_at_ = now_ms;
  return !repeated;
}

}  // namespace furby
