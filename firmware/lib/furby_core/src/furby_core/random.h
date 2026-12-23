// Small deterministic generator (xorshift32). Seeded from hardware entropy on the device and
// with a constant in tests, so randomised behaviour stays reproducible where it matters.
#pragma once

#include <cstdint>

namespace furby {

class Random {
 public:
  explicit Random(uint32_t seed = 1) : state_(seed != 0 ? seed : 1) {}

  uint32_t next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }

  // Uniform enough for behaviour: an integer in [low, high].
  uint32_t between(uint32_t low, uint32_t high) {
    if (high <= low) return low;
    return low + next() % (high - low + 1);
  }

 private:
  uint32_t state_;
};

}  // namespace furby
