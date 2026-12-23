#include <unity.h>

#include <string>
#include <thread>
#include <vector>

#include "furby_core/log.h"
#include "furby_core/mailbox.h"
#include "furby_core/random.h"
#include "furby_core/ring_buffer.h"
#include "furby_core/time.h"
#include "furby_version.h"

using namespace furby;

void setUp() {}
void tearDown() {}

void test_version_reads_like_a_version() {
  TEST_ASSERT_TRUE(FURBY_VERSION[0] >= '0' && FURBY_VERSION[0] <= '9');
}

void test_timer_fires_once_and_survives_the_counter_wrap() {
  Timer timer;
  TEST_ASSERT_FALSE(timer.fire(123));
  timer.arm(0xFFFFFFF0u, 100);
  TEST_ASSERT_FALSE(timer.fire(0xFFFFFFFFu));
  TEST_ASSERT_FALSE(timer.fire(50));
  TEST_ASSERT_TRUE(timer.fire(84));
  TEST_ASSERT_FALSE(timer.fire(85));
}

void test_ring_buffer_wraps_and_never_overfills() {
  RingBuffer<int> ring(5);
  const int data[] = {1, 2, 3, 4, 5, 6, 7};
  int out[8] = {};
  TEST_ASSERT_EQUAL(5, ring.write(data, 7));
  TEST_ASSERT_EQUAL(0, ring.write(data, 1));
  TEST_ASSERT_EQUAL(3, ring.read(out, 3));
  TEST_ASSERT_EQUAL(3, ring.write(data, 7));
  TEST_ASSERT_EQUAL(5, ring.read(out, 8));
  const int expected[] = {4, 5, 1, 2, 3};
  TEST_ASSERT_EQUAL_INT_ARRAY(expected, out, 5);
  TEST_ASSERT_TRUE(ring.empty());
}

void test_ring_buffer_between_two_threads() {
  RingBuffer<uint32_t> ring(64);
  constexpr uint32_t kCount = 200000;
  std::thread producer([&] {
    uint32_t next = 0;
    while (next < kCount) {
      if (ring.write(&next, 1) == 1) {
        ++next;
      } else {
        std::this_thread::yield();
      }
    }
  });
  uint32_t expected = 0;
  uint32_t chunk[7];
  bool in_order = true;
  while (expected < kCount) {
    const size_t n = ring.read(chunk, 7);
    if (n == 0) std::this_thread::yield();
    for (size_t i = 0; i < n; ++i) in_order &= chunk[i] == expected++;
  }
  producer.join();
  TEST_ASSERT_TRUE(in_order);
}

void test_mailbox_keeps_order_and_counts_what_it_drops() {
  Mailbox<int, 3> box;
  for (int i = 0; i < 5; ++i) box.push(i);
  TEST_ASSERT_EQUAL(2, box.dropped());
  TEST_ASSERT_EQUAL(0, *box.pop());
  box.push(9);
  TEST_ASSERT_EQUAL(1, *box.pop());
  TEST_ASSERT_EQUAL(2, *box.pop());
  TEST_ASSERT_EQUAL(9, *box.pop());
  TEST_ASSERT_FALSE(box.pop().has_value());
}

void test_random_stays_in_range() {
  Random random(42);
  bool low = false;
  bool high = false;
  for (int i = 0; i < 1000; ++i) {
    const uint32_t v = random.between(3, 6);
    TEST_ASSERT_TRUE(v >= 3 && v <= 6);
    low |= v == 3;
    high |= v == 6;
  }
  TEST_ASSERT_TRUE(low && high);
  TEST_ASSERT_EQUAL(8, random.between(8, 2));
}

namespace {
std::string logged;
}

void test_log_truncates_instead_of_overflowing() {
  FURBY_LOGI("x", "no sink, no crash");
  setLogSink([](LogLevel, const char*, const char* message) { logged = message; });
  FURBY_LOGI("x", "%s", std::string(500, 'a').c_str());
  setLogSink(nullptr);
  TEST_ASSERT_EQUAL(191, logged.size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_version_reads_like_a_version);
  RUN_TEST(test_timer_fires_once_and_survives_the_counter_wrap);
  RUN_TEST(test_ring_buffer_wraps_and_never_overfills);
  RUN_TEST(test_ring_buffer_between_two_threads);
  RUN_TEST(test_mailbox_keeps_order_and_counts_what_it_drops);
  RUN_TEST(test_random_stays_in_range);
  RUN_TEST(test_log_truncates_instead_of_overflowing);
  return UNITY_END();
}
