#include <unity.h>

#include <vector>

#include "furby_system/boot_guard.h"
#include "furby_system/link_supervisor.h"

using namespace furby;
using Action = LinkSupervisor::Action;

void setUp() {}
void tearDown() {}

void test_repeated_early_deaths_lead_to_safe_mode() {
  uint32_t stored = 0;
  for (uint32_t i = 0; i < BootGuard::kMaxFailedStarts; ++i) {
    BootGuard guard(stored);
    TEST_ASSERT_FALSE(guard.safeMode());
    stored = guard.counter();
    TEST_ASSERT_FALSE(guard.tick(BootGuard::kHealthyAfterMs - 1));
  }
  BootGuard guard(stored);
  TEST_ASSERT_TRUE(guard.safeMode());
  TEST_ASSERT_TRUE(guard.tick(BootGuard::kHealthyAfterMs));
  TEST_ASSERT_FALSE_MESSAGE(BootGuard(guard.counter()).safeMode(), "a restart tries again");
}

void test_a_healthy_run_clears_the_counter_once() {
  BootGuard guard(3);
  TEST_ASSERT_TRUE(guard.tick(BootGuard::kHealthyAfterMs));
  TEST_ASSERT_EQUAL(0, guard.counter());
  TEST_ASSERT_FALSE(guard.tick(BootGuard::kHealthyAfterMs + 1));
}

void test_networks_alternate_then_the_radio_is_reset() {
  LinkSupervisor link(2);
  std::vector<int> tried;
  int resets = 0;
  for (Millis now = 0; now < 200000; now += 100) {
    const Action action = link.tick(now, false);
    if (action == Action::kConnect) tried.push_back(link.network());
    resets += action == Action::kResetRadio ? 1 : 0;
    TEST_ASSERT_NOT_EQUAL(static_cast<int>(Action::kRestart), static_cast<int>(action));
  }
  TEST_ASSERT_GREATER_OR_EQUAL(7, tried.size());
  for (int i = 0; i < 6; ++i) TEST_ASSERT_EQUAL(i % 2, tried[i]);
  TEST_ASSERT_EQUAL(1, resets);
}

void test_never_restarts_without_a_network_that_ever_worked() {
  LinkSupervisor link(1);
  for (Millis now = 0; now < 24u * 3600 * 1000; now += 1000) {
    TEST_ASSERT_NOT_EQUAL(static_cast<int>(Action::kRestart),
                          static_cast<int>(link.tick(now, false)));
  }
}

void test_ten_minutes_without_wifi_recover_without_a_restart() {
  LinkSupervisor link(2);
  Millis now = 0;
  link.tick(now, false);
  link.tick(now += 3000, true);
  for (Millis end = now + 600000; now < end; now += 100) {
    TEST_ASSERT_NOT_EQUAL(static_cast<int>(Action::kRestart),
                          static_cast<int>(link.tick(now, false)));
  }
  // The network is back: the next attempt must come within the pause after a radio reset.
  bool attempted = false;
  for (Millis end = now + LinkSupervisor::kLongPauseMs + 100; now < end; now += 100) {
    attempted |= link.tick(now, false) == Action::kConnect;
  }
  TEST_ASSERT_TRUE(attempted);
  link.tick(now, true);
  TEST_ASSERT_EQUAL(1, link.reconnects());
}

void test_restart_is_the_last_resort() {
  LinkSupervisor link(1);
  link.tick(0, true);
  Millis now = 1000;
  Action action = Action::kNone;
  while (action != Action::kRestart && now < 2 * LinkSupervisor::kRestartAfterMs) {
    action = link.tick(now += 1000, false);
  }
  TEST_ASSERT_INT_WITHIN(5000, LinkSupervisor::kRestartAfterMs, now);
}

void test_without_credentials_nothing_happens() {
  LinkSupervisor link(0);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::kNone), static_cast<int>(link.tick(1000, false)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_repeated_early_deaths_lead_to_safe_mode);
  RUN_TEST(test_a_healthy_run_clears_the_counter_once);
  RUN_TEST(test_networks_alternate_then_the_radio_is_reset);
  RUN_TEST(test_never_restarts_without_a_network_that_ever_worked);
  RUN_TEST(test_ten_minutes_without_wifi_recover_without_a_restart);
  RUN_TEST(test_restart_is_the_last_resort);
  RUN_TEST(test_without_credentials_nothing_happens);
  return UNITY_END();
}
