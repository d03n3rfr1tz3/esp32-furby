#include <unity.h>

#include "furby_policy/policy.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

LocalTime at(int hour, int minute = 0) {
  LocalTime time;
  time.valid = true;
  time.minute_of_day = hour * 60 + minute;
  return time;
}

Policy make(const Settings& settings = {}) {
  Policy policy;
  policy.configure(settings);
  return policy;
}

}  // namespace

void test_windows_end_exactly_at_the_boundary() {
  Policy policy = make();
  const auto unprompted = [&](int hour, int minute) {
    policy.update(0, at(hour, minute), true);
    return policy.decide(Occasion::kUnprompted);
  };
  TEST_ASSERT_FALSE(unprompted(7, 59).motor);
  TEST_ASSERT_FALSE(unprompted(7, 59).speech);
  TEST_ASSERT_TRUE(unprompted(8, 0).motor);
  TEST_ASSERT_TRUE(unprompted(8, 0).speech);
  TEST_ASSERT_TRUE(unprompted(19, 59).motor);
  TEST_ASSERT_FALSE(unprompted(20, 0).motor);
  TEST_ASSERT_TRUE(unprompted(21, 59).speech);
  TEST_ASSERT_FALSE(unprompted(22, 0).speech);
}

void test_volume_follows_the_schedule() {
  Policy policy = make();
  const int expected[24] = {25, 25, 25, 25, 25, 25, 25, 25, 50, 75, 75, 75,
                            75, 75, 75, 75, 75, 75, 75, 50, 25, 25, 25, 25};
  for (int hour = 0; hour < 24; ++hour) {
    policy.update(0, at(hour), true);
    TEST_ASSERT_EQUAL(expected[hour], policy.volume());
  }
}

void test_direct_request_at_night_is_answered_quietly_without_motor() {
  Policy policy = make();
  policy.update(0, at(23), true);
  const Verdict verdict = policy.decide(Occasion::kDirect);
  TEST_ASSERT_TRUE(verdict.speech);
  TEST_ASSERT_FALSE(verdict.motor);
  TEST_ASSERT_EQUAL(25, verdict.volume_pct);
  TEST_ASSERT_EQUAL_FLOAT(1, verdict.eyes);
}

void test_alarm_overrides_everything() {
  Policy policy = make();
  policy.update(0, at(3), false);
  policy.setVolume(0);
  const Verdict verdict = policy.decide(Occasion::kAlarm);
  TEST_ASSERT_TRUE(verdict.speech);
  TEST_ASSERT_TRUE(verdict.motor);
  TEST_ASSERT_EQUAL(90, verdict.volume_pct);
  TEST_ASSERT_EQUAL_FLOAT(1, verdict.eyes);
}

void test_eyes_at_night() {
  Settings settings;
  Policy policy = make(settings);
  policy.update(0, at(23), true);
  TEST_ASSERT_EQUAL_FLOAT(0, policy.decide(Occasion::kUnprompted).eyes);
  settings.eyes.pwm_usable = true;
  policy.configure(settings);
  TEST_ASSERT_EQUAL_FLOAT(0.1f, policy.decide(Occasion::kUnprompted).eyes);
  TEST_ASSERT_EQUAL_FLOAT(0.1f, policy.decide(Occasion::kDirect).eyes);
}

void test_undocked_unprompted_speech_is_rationed() {
  Policy policy = make();
  policy.update(0, at(12), false);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).speech);
  policy.unpromptedSpeechStarted();
  policy.update(599000, at(12), false);
  TEST_ASSERT_FALSE(policy.decide(Occasion::kUnprompted).speech);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kDirect).speech);
  policy.update(599000, at(12), true);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).speech);
  policy.update(600000, at(12), false);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).speech);
  TEST_ASSERT_EQUAL(4, policy.idleFactor());
}

void test_unknown_time_follows_the_setting() {
  Settings settings;
  Policy policy = make(settings);
  policy.update(0, {}, true);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).speech);
  TEST_ASSERT_EQUAL(75, policy.volume());
  settings.quiet.unknown_time = UnknownTime::kQuiet;
  policy.configure(settings);
  TEST_ASSERT_FALSE(policy.decide(Occasion::kUnprompted).speech);
  TEST_ASSERT_FALSE(policy.decide(Occasion::kUnprompted).motor);
  TEST_ASSERT_EQUAL(25, policy.volume());
}

void test_schedule_can_be_switched_off() {
  Settings settings;
  settings.quiet.enabled = false;
  Policy policy = make(settings);
  policy.update(0, at(3), true);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).motor);
  TEST_ASSERT_EQUAL(75, policy.volume());
}

void test_window_across_midnight() {
  Settings settings;
  settings.quiet.speech_from = 22 * 60;
  settings.quiet.speech_to = 6 * 60;
  Policy policy = make(settings);
  policy.update(0, at(23), true);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).speech);
  policy.update(0, at(5, 59), true);
  TEST_ASSERT_TRUE(policy.decide(Occasion::kUnprompted).speech);
  policy.update(0, at(12), true);
  TEST_ASSERT_FALSE(policy.decide(Occasion::kUnprompted).speech);
}

void test_manual_volume_holds_until_the_next_step() {
  Settings settings;
  settings.audio.volume_max_pct = 80;
  Policy policy = make(settings);
  policy.update(0, at(12), true);
  policy.setVolume(95);
  TEST_ASSERT_EQUAL(80, policy.volume());
  policy.setVolume(0);
  policy.update(0, at(18, 59), true);
  TEST_ASSERT_EQUAL(0, policy.volume());
  policy.update(0, at(19), true);
  TEST_ASSERT_EQUAL(50, policy.volume());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_windows_end_exactly_at_the_boundary);
  RUN_TEST(test_volume_follows_the_schedule);
  RUN_TEST(test_direct_request_at_night_is_answered_quietly_without_motor);
  RUN_TEST(test_alarm_overrides_everything);
  RUN_TEST(test_eyes_at_night);
  RUN_TEST(test_undocked_unprompted_speech_is_rationed);
  RUN_TEST(test_unknown_time_follows_the_setting);
  RUN_TEST(test_schedule_can_be_switched_off);
  RUN_TEST(test_window_across_midnight);
  RUN_TEST(test_manual_volume_holds_until_the_next_step);
  return UNITY_END();
}
