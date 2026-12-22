#include "furby_audio/converters.h"

#include <algorithm>

namespace furby {
namespace {

// Half-band FIR in Q15, windowed; every second coefficient beside the centre is zero.
constexpr std::array<int32_t, 15> kHalfBand = {-102, 0, 608,   0, -2137, 0, 9891, 16248,
                                               9891, 0, -2137, 0, 608,   0, -102};

}  // namespace

bool HalfRate::push(int16_t in, int16_t& out) {
  history_[head_] = in;
  head_ = (head_ + 1) % kTaps;
  second_ = !second_;
  if (second_) return false;
  int64_t sum = 0;
  for (int i = 0; i < kTaps; ++i) {
    sum += static_cast<int64_t>(history_[(head_ + i) % kTaps]) * kHalfBand[i];
  }
  out = static_cast<int16_t>(std::clamp<int64_t>(sum >> 15, -32768, 32767));
  return true;
}

}  // namespace furby
