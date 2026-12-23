#include <unity.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <vector>

#include "../support/fake_gearbox.h"
#include "furby_motion/motion_controller.h"

using namespace furby;

namespace {

struct Rig {
  FakeGearbox box;
  MotionController motion{box, box};
  Settings::Motion config;
  Millis now = 1000;

  Rig() {
    config.enabled = true;
    box.place(100);
    motion.configure(config);
    motion.tick(now);
  }
  void run(Millis duration) {
    for (Millis i = 0; i < duration; ++i) {
      ++now;
      box.step();
      motion.tick(now);
    }
  }
  bool runUntil(const std::function<bool()>& done, Millis limit = 60000) {
    for (Millis i = 0; i < limit; ++i) {
      if (done()) return true;
      run(1);
    }
    return done();
  }
  bool settle() {
    return runUntil([&] {
      return motion.status().state == MotionState::kIdle ||
             motion.status().state == MotionState::kFault;
    });
  }
  void homeNow() {
    TEST_ASSERT_TRUE(motion.home());
    TEST_ASSERT_TRUE(settle());
    TEST_ASSERT_TRUE(motion.status().homed);
  }
  int positionError() const {
    int d = std::abs(motion.status().position - box.position());
    return d > box.steps_per_rev / 2 ? box.steps_per_rev - d : d;
  }
};

int distance(int a, int b, int rev) {
  const int d = std::abs(a - b) % rev;
  return d > rev / 2 ? rev - d : d;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_disabled_motor_never_moves() {
  Rig rig;
  rig.config.enabled = false;
  rig.motion.configure(rig.config);
  TEST_ASSERT_FALSE(rig.motion.home());
  TEST_ASSERT_FALSE(rig.motion.moveTo(10));
  TEST_ASSERT_FALSE(rig.motion.jog(10));
  rig.run(2000);
  TEST_ASSERT_EQUAL(0, rig.box.run_ms);
}

void test_move_needs_homing_first() {
  Rig rig;
  TEST_ASSERT_FALSE(rig.motion.moveTo(200));
}

void test_homing_finds_the_true_zero_and_measures_the_revolution() {
  Rig rig;
  rig.homeNow();
  TEST_ASSERT_EQUAL(416, rig.motion.status().measured_steps);
  TEST_ASSERT_LESS_OR_EQUAL(1, rig.positionError());
}

void test_homing_starting_on_the_switch() {
  Rig rig;
  rig.box.place(5);
  rig.run(1);
  rig.homeNow();
  TEST_ASSERT_LESS_OR_EQUAL(1, rig.positionError());
}

void test_homing_reproduces_the_zero_from_anywhere() {
  for (int start : {0, 11, 12, 13, 200, 415}) {
    Rig rig;
    rig.box.place(start);
    rig.run(1);
    rig.homeNow();
    TEST_ASSERT_LESS_OR_EQUAL_MESSAGE(1, rig.positionError(), "zero drifted");
  }
}

void test_homing_adopts_a_slightly_different_revolution() {
  Rig rig;
  rig.box.steps_per_rev = 400;
  rig.homeNow();
  TEST_ASSERT_EQUAL(400, rig.motion.status().measured_steps);
  TEST_ASSERT_TRUE(rig.motion.moveTo(390));
  TEST_ASSERT_TRUE(rig.settle());
  TEST_ASSERT_LESS_OR_EQUAL(4, distance(390, rig.box.position(), 400));
}

void test_homing_rejects_an_implausible_revolution() {
  Rig rig;
  rig.config.steps_per_rev = 800;
  rig.config.auto_rehome = 0;
  rig.motion.configure(rig.config);
  rig.motion.home();
  rig.settle();
  TEST_ASSERT_EQUAL(static_cast<int>(MotionFault::kLostPosition),
                    static_cast<int>(rig.motion.status().fault));
  TEST_ASSERT_EQUAL(416, rig.motion.status().measured_steps);
}

void test_contact_bounce_does_not_shift_the_zero() {
  Rig rig;
  rig.box.sync_bounces = 3;
  rig.homeNow();
  for (int target : {50, 380, 5, 200, 20, 400, 100}) {
    TEST_ASSERT_TRUE(rig.motion.moveTo(target));
    TEST_ASSERT_TRUE(rig.settle());
    TEST_ASSERT_TRUE_MESSAGE(rig.motion.status().homed, "bounce was taken for a lost position");
    TEST_ASSERT_LESS_OR_EQUAL(1, rig.positionError());
    rig.run(3000);  // keep the budget out of this test
  }
}

void test_ten_moves_to_the_same_angle_land_within_tolerance() {
  for (const StopMode mode : {StopMode::kBrake, StopMode::kCoast}) {
    Rig rig;
    rig.config.stop_mode = mode;
    rig.config.window_max_ms = 60000;
    rig.config.window_max_undocked_ms = 60000;
    rig.motion.configure(rig.config);
    rig.homeNow();
    for (int i = 0; i < 10; ++i) {
      TEST_ASSERT_TRUE(rig.motion.moveTo(300));
      TEST_ASSERT_TRUE(rig.settle());
      TEST_ASSERT_LESS_OR_EQUAL(4, distance(300, rig.box.position(), 416));
      TEST_ASSERT_TRUE(rig.motion.moveTo((i * 37) % 416));
      TEST_ASSERT_TRUE(rig.settle());
      rig.run(2000);
    }
  }
}

void test_moves_take_the_shorter_way() {
  Rig rig;
  rig.homeNow();
  rig.motion.moveTo(20);
  rig.settle();
  const uint32_t before = rig.box.reading.edges;
  rig.motion.moveTo(400);
  rig.settle();
  TEST_ASSERT_LESS_THAN(60, rig.box.reading.edges - before);
}

void test_blocking_the_gearbox_raises_a_stall_in_time() {
  Rig rig;
  rig.config.auto_rehome = 0;
  rig.motion.configure(rig.config);
  rig.homeNow();
  TEST_ASSERT_TRUE(rig.motion.moveTo(200));
  rig.run(100);
  rig.box.blocked = true;
  const Millis start = rig.now;
  TEST_ASSERT_TRUE(rig.runUntil([&] { return !rig.box.driven; }));
  TEST_ASSERT_LESS_OR_EQUAL(rig.config.stall_ms + 5, rig.now - start);
  TEST_ASSERT_EQUAL(static_cast<int>(MotionFault::kStall),
                    static_cast<int>(rig.motion.status().fault));
  TEST_ASSERT_FALSE(rig.motion.status().homed);
  TEST_ASSERT_EQUAL(1, rig.motion.status().stalls);
  rig.run(20000);
  TEST_ASSERT_FALSE_MESSAGE(rig.box.driven, "must stay off without automatic homing");
}

void test_rehomes_after_a_fault_and_clears_it() {
  Rig rig;
  rig.homeNow();
  rig.motion.moveTo(200);
  rig.run(100);
  rig.box.blocked = true;
  rig.runUntil([&] { return rig.motion.status().state == MotionState::kFault; });
  rig.box.blocked = false;
  TEST_ASSERT_TRUE(rig.runUntil([&] { return rig.motion.status().homed; }));
  rig.settle();
  TEST_ASSERT_EQUAL(static_cast<int>(MotionFault::kNone),
                    static_cast<int>(rig.motion.status().fault));
  TEST_ASSERT_EQUAL_MESSAGE(1, rig.motion.status().stalls, "the counter must survive");
}

void test_gives_up_after_the_configured_number_of_attempts() {
  Rig rig;
  rig.box.blocked = true;
  rig.motion.home();
  rig.run(60000);
  TEST_ASSERT_EQUAL(1 + rig.config.auto_rehome, rig.motion.status().stalls);
  TEST_ASSERT_EQUAL(static_cast<int>(MotionState::kFault),
                    static_cast<int>(rig.motion.status().state));
}

void test_dead_encoder_is_a_stall() {
  Rig rig;
  rig.box.encoder_dead = true;
  rig.motion.home();
  TEST_ASSERT_TRUE(
      rig.runUntil([&] { return rig.motion.status().state == MotionState::kFault; }, 1000));
}

void test_missing_sync_switch_is_reported() {
  Rig rig;
  rig.box.sync_dead = true;
  rig.config.auto_rehome = 0;
  rig.motion.configure(rig.config);
  rig.motion.home();
  rig.settle();
  TEST_ASSERT_EQUAL(static_cast<int>(MotionFault::kSyncMissing),
                    static_cast<int>(rig.motion.status().fault));
}

void test_slipped_gears_are_noticed_at_the_sync_switch() {
  Rig rig;
  rig.homeNow();
  rig.motion.moveTo(350);
  rig.settle();
  rig.box.angle -= 40;  // the shaft jumps without an encoder edge
  rig.box.at -= 40;
  rig.run(1);
  rig.motion.moveTo(60);
  TEST_ASSERT_TRUE(rig.runUntil([&] { return rig.motion.status().faults == 1; }));
  TEST_ASSERT_TRUE(rig.runUntil([&] { return rig.motion.status().homed; }));
  TEST_ASSERT_LESS_OR_EQUAL(1, rig.positionError());
}

void test_small_drift_is_corrected_on_the_way() {
  Rig rig;
  rig.homeNow();
  rig.motion.moveTo(380);
  rig.settle();
  rig.box.angle -= 5;
  rig.box.at -= 5;
  rig.motion.moveTo(60);
  rig.settle();
  TEST_ASSERT_EQUAL(1, rig.motion.status().resyncs);
  TEST_ASSERT_EQUAL(0, rig.motion.status().faults);
  TEST_ASSERT_LESS_OR_EQUAL(4, distance(60, rig.box.position(), 416));
}

void test_continuous_run_is_limited() {
  Rig rig;
  rig.config.max_run_ms = 500;
  rig.motion.configure(rig.config);
  rig.motion.home();
  int run = 0;
  int longest = 0;
  for (int i = 0; i < 20000 && !rig.motion.status().homed; ++i) {
    rig.run(1);
    run = rig.box.driven ? run + 1 : 0;
    longest = std::max(longest, run);
  }
  TEST_ASSERT_TRUE_MESSAGE(rig.motion.status().homed, "homing must resume after the pause");
  TEST_ASSERT_LESS_OR_EQUAL(502, longest);
  TEST_ASSERT_LESS_OR_EQUAL(1, rig.positionError());
}

void test_a_new_target_does_not_shorten_the_rest_after_a_long_run() {
  Rig rig;
  rig.config.max_run_ms = 500;
  rig.motion.configure(rig.config);
  rig.homeNow();
  rig.run(2000);
  int driven = 0;
  int rest = 0;
  for (int i = 0; i < 5000; ++i) {
    // Always a little ahead, so that the shaft never arrives.
    if (i % 100 == 0) rig.motion.moveTo(rig.motion.status().position + 150);
    rig.run(1);
    if (rig.box.driven && rest == 0) ++driven;
    if (!rig.box.driven && driven > 0) ++rest;
    if (rig.box.driven && rest > 0) break;
  }
  TEST_ASSERT_GREATER_OR_EQUAL(495, driven);
  TEST_ASSERT_GREATER_OR_EQUAL(990, rest);
  TEST_ASSERT_LESS_THAN(1500, rest);
}

void test_duty_budget_holds_in_every_window() {
  Rig rig;
  rig.config.window_s = 10;
  rig.config.window_max_ms = 3000;
  rig.config.window_max_undocked_ms = 3000;
  rig.motion.configure(rig.config);
  rig.motion.home();
  std::vector<char> driven;
  int target = 0;
  for (int i = 0; i < 60000; ++i) {
    if (rig.motion.idle()) rig.motion.moveTo(target = (target + 150) % 416);
    rig.run(1);
    driven.push_back(rig.box.driven ? 1 : 0);
  }
  int in_window = 0;
  int worst = 0;
  for (size_t i = 0; i < driven.size(); ++i) {
    in_window += driven[i];
    if (i >= 10000) in_window -= driven[i - 10000];
    worst = std::max(worst, in_window);
  }
  // The window moves in slots of a thirtieth, which is the most the limit can be exceeded by.
  TEST_ASSERT_LESS_OR_EQUAL(3000 + 10000 / 30 + 5, worst);
  TEST_ASSERT_GREATER_THAN_MESSAGE(1500, worst, "the budget should be usable");
}

void test_undocked_budget_is_stricter_and_mechanical_limit_identical() {
  int used[2];
  for (int docked = 0; docked < 2; ++docked) {
    Rig rig;
    rig.config.window_max_ms = 8000;
    rig.config.window_max_undocked_ms = 4000;
    rig.motion.configure(rig.config);
    rig.motion.setDocked(docked == 1);
    rig.motion.home();
    int target = 0;
    for (int i = 0; i < 30000; ++i) {
      if (rig.motion.idle()) rig.motion.moveTo(target = (target + 150) % 416);
      rig.run(1);
    }
    used[docked] = rig.box.run_ms;
  }
  TEST_ASSERT_LESS_OR_EQUAL(4010, used[0]);
  TEST_ASSERT_GREATER_THAN(4010, used[1]);
  TEST_ASSERT_LESS_OR_EQUAL(8010, used[1]);
}

void test_reversing_mid_move_waits_for_standstill() {
  Rig rig;
  rig.homeNow();
  rig.motion.moveTo(150);
  rig.run(200);
  rig.motion.moveTo(380);
  rig.settle();
  TEST_ASSERT_EQUAL(0, rig.box.shoot_throughs);
  TEST_ASSERT_LESS_OR_EQUAL(4, distance(380, rig.box.position(), 416));
}

void test_retarget_in_the_same_direction_does_not_stop() {
  Rig rig;
  rig.homeNow();
  rig.motion.moveTo(100);
  rig.run(150);
  TEST_ASSERT_TRUE(rig.box.driven);
  rig.motion.moveTo(180);
  rig.run(1);
  TEST_ASSERT_TRUE(rig.box.driven);
  rig.settle();
  TEST_ASSERT_LESS_OR_EQUAL(4, distance(180, rig.box.position(), 416));
}

void test_stop_ends_a_move_and_an_aborted_homing_is_not_homed() {
  Rig rig;
  rig.motion.home();
  rig.run(100);
  rig.motion.stop();
  TEST_ASSERT_FALSE(rig.box.driven);
  rig.settle();
  TEST_ASSERT_FALSE(rig.motion.status().homed);
  TEST_ASSERT_TRUE(rig.motion.idle());
}

void test_jog_works_without_homing() {
  Rig rig;
  const int before = rig.box.position();
  TEST_ASSERT_TRUE(rig.motion.jog(-20));
  rig.settle();
  TEST_ASSERT_INT_WITHIN(4, before - 20, rig.box.position());
}

void test_inverted_motor_still_homes() {
  // With `inverted`, "forward" is the other physical direction, and the switch closes at its
  // far edge. The zero moves with it, but it is still one repeatable point.
  Rig rig;
  rig.config.inverted = true;
  rig.motion.configure(rig.config);
  rig.homeNow();
  const int zero = (rig.box.position() + rig.motion.status().position) % 416;
  rig.homeNow();
  TEST_ASSERT_INT_WITHIN(1, zero, (rig.box.position() + rig.motion.status().position) % 416);
}

void test_counter_wrap_is_harmless() {
  FakeGearbox box;
  box.place(100);
  box.reading.edges = 0xFFFFFFF0u;
  MotionController motion(box, box);
  Settings::Motion config;
  config.enabled = true;
  motion.configure(config);
  Millis now = 0xFFFFFF00u;
  motion.tick(now);
  motion.home();
  for (int i = 0; i < 20000 && !motion.status().homed; ++i) {
    box.step();
    motion.tick(++now);
  }
  TEST_ASSERT_TRUE(motion.status().homed);
  TEST_ASSERT_EQUAL(416, motion.status().measured_steps);
}

// Talking reverses the shaft several times a second, faster than the stall timeout.
void test_a_stall_is_found_across_reversals() {
  Rig rig;
  rig.config.auto_rehome = 0;
  rig.motion.configure(rig.config);
  rig.homeNow();
  rig.motion.moveTo(200);
  rig.settle();
  rig.box.blocked = true;
  Millis driven = 0;
  for (Millis i = 0; i < 20000 && rig.motion.status().state != MotionState::kFault; ++i) {
    if (i % 200 == 0) rig.motion.moveTo(i % 400 == 0 ? 230 : 170);
    rig.run(1);
    driven += rig.box.driven ? 1 : 0;
  }
  TEST_ASSERT_EQUAL(static_cast<int>(MotionFault::kStall),
                    static_cast<int>(rig.motion.status().fault));
  TEST_ASSERT_LESS_OR_EQUAL(rig.config.stall_ms + 5, driven);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_disabled_motor_never_moves);
  RUN_TEST(test_move_needs_homing_first);
  RUN_TEST(test_homing_finds_the_true_zero_and_measures_the_revolution);
  RUN_TEST(test_homing_starting_on_the_switch);
  RUN_TEST(test_homing_reproduces_the_zero_from_anywhere);
  RUN_TEST(test_homing_adopts_a_slightly_different_revolution);
  RUN_TEST(test_homing_rejects_an_implausible_revolution);
  RUN_TEST(test_contact_bounce_does_not_shift_the_zero);
  RUN_TEST(test_ten_moves_to_the_same_angle_land_within_tolerance);
  RUN_TEST(test_moves_take_the_shorter_way);
  RUN_TEST(test_blocking_the_gearbox_raises_a_stall_in_time);
  RUN_TEST(test_rehomes_after_a_fault_and_clears_it);
  RUN_TEST(test_gives_up_after_the_configured_number_of_attempts);
  RUN_TEST(test_dead_encoder_is_a_stall);
  RUN_TEST(test_missing_sync_switch_is_reported);
  RUN_TEST(test_slipped_gears_are_noticed_at_the_sync_switch);
  RUN_TEST(test_small_drift_is_corrected_on_the_way);
  RUN_TEST(test_continuous_run_is_limited);
  RUN_TEST(test_a_new_target_does_not_shorten_the_rest_after_a_long_run);
  RUN_TEST(test_duty_budget_holds_in_every_window);
  RUN_TEST(test_undocked_budget_is_stricter_and_mechanical_limit_identical);
  RUN_TEST(test_reversing_mid_move_waits_for_standstill);
  RUN_TEST(test_retarget_in_the_same_direction_does_not_stop);
  RUN_TEST(test_stop_ends_a_move_and_an_aborted_homing_is_not_homed);
  RUN_TEST(test_jog_works_without_homing);
  RUN_TEST(test_inverted_motor_still_homes);
  RUN_TEST(test_counter_wrap_is_harmless);
  RUN_TEST(test_a_stall_is_found_across_reversals);
  return UNITY_END();
}
