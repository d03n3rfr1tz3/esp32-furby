// Bounded message queue between tasks. A full mailbox drops the newest message and counts it,
// because a behaviour layer that blocks is worse than one that misses a blink.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <utility>

namespace furby {

template <typename T, size_t N>
class Mailbox {
 public:
  bool push(T message) {
    const std::scoped_lock lock(mutex_);
    if (count_ == N) {
      ++dropped_;
      return false;
    }
    items_[(first_ + count_) % N] = std::move(message);
    ++count_;
    return true;
  }

  std::optional<T> pop() {
    const std::scoped_lock lock(mutex_);
    if (count_ == 0) return std::nullopt;
    std::optional<T> message(std::move(items_[first_]));
    first_ = (first_ + 1) % N;
    --count_;
    return message;
  }

  uint32_t dropped() const {
    const std::scoped_lock lock(mutex_);
    return dropped_;
  }

 private:
  mutable std::mutex mutex_;
  std::array<T, N> items_{};
  size_t first_ = 0;
  size_t count_ = 0;
  uint32_t dropped_ = 0;
};

}  // namespace furby
