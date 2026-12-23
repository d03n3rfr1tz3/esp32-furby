// Lock-free single-producer, single-consumer ring buffer.
//
// One task writes, one task reads; neither ever blocks. The storage is allocated once, at
// construction, so the audio path never touches the heap while it runs.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <memory>
#include <type_traits>

namespace furby {

template <typename T>
class RingBuffer {
  static_assert(std::is_trivially_copyable_v<T>);

 public:
  explicit RingBuffer(size_t capacity) : size_(capacity + 1), data_(new T[capacity + 1]) {}

  size_t capacity() const { return size_ - 1; }

  size_t used() const {
    const size_t head = head_.load(std::memory_order_acquire);
    const size_t tail = tail_.load(std::memory_order_acquire);
    return head >= tail ? head - tail : size_ - tail + head;
  }

  size_t free() const { return capacity() - used(); }
  bool empty() const { return used() == 0; }

  // Producer side. Writes as much as fits and returns that count.
  size_t write(const T* src, size_t count) {
    const size_t head = head_.load(std::memory_order_relaxed);
    const size_t n = std::min(count, free());
    const size_t first = std::min(n, size_ - head);
    std::memcpy(data_.get() + head, src, first * sizeof(T));
    std::memcpy(data_.get(), src + first, (n - first) * sizeof(T));
    head_.store((head + n) % size_, std::memory_order_release);
    return n;
  }

  // Consumer side. Reads up to `count` elements and returns how many it got.
  size_t read(T* dst, size_t count) {
    const size_t tail = tail_.load(std::memory_order_relaxed);
    const size_t n = std::min(count, used());
    const size_t first = std::min(n, size_ - tail);
    std::memcpy(dst, data_.get() + tail, first * sizeof(T));
    std::memcpy(dst + first, data_.get(), (n - first) * sizeof(T));
    tail_.store((tail + n) % size_, std::memory_order_release);
    return n;
  }

  // Consumer side: drop everything written so far.
  void clear() { tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release); }

 private:
  const size_t size_;
  std::unique_ptr<T[]> data_;
  std::atomic<size_t> head_{0};  // written by the producer only
  std::atomic<size_t> tail_{0};  // written by the consumer only
};

}  // namespace furby
