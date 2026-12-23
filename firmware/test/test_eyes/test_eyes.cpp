#include <unity.h>

#include "furby_eyes/eyes.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

// Counts how often the output switches on within `duration`.
int risingEdges(Eyes& eyes, Millis start, Millis duration) {
  int edges = 0;
  bool on = false;
  for (Millis t = 0; t < duration; t += 5) {
    const bool now_on = eyes.level(start + t, 1.0f) > 0.5f;
    edges += now_on && !on ? 1 : 0;
    on = now_on;
  }
  return edges;
}

}  // namespace

void test_patterns_are_distinguishable_with_and_without_pwm() {
  for (const bool dimmable : {false, true}) {
    Eyes eyes;
    eyes.configure(dimmable);
    TEST_ASSERT_EQUAL(0, risingEdges(eyes, 0, 12000));
    eyes.set(EyeLayer::kRest, EyePattern::kSteady);
    TEST_ASSERT_EQUAL(1, risingEdges(eyes, 0, 12000));
    eyes.set(EyeLayer::kRest, EyePattern::kSlowPulse);
    TEST_ASSERT_INT_WITHIN(1, 5, risingEdges(eyes, 0, 12000));
    eyes.set(EyeLayer::kRest, EyePattern::kFastBlink);
    TEST_ASSERT_INT_WITHIN(1, 50, risingEdges(eyes, 0, 12000));
    eyes.set(EyeLayer::kRest, EyePattern::kDoubleBlink);
    TEST_ASSERT_INT_WITHIN(1, 20, risingEdges(eyes, 0, 12000));
  }
}

void test_the_highest_layer_wins_and_effects_expire() {
  Eyes eyes;
  eyes.set(EyeLayer::kRest, EyePattern::kSteady);
  eyes.set(EyeLayer::kAssistant, EyePattern::kSlowPulse);
  eyes.setFor(EyeLayer::kReaction, EyePattern::kFastBlink, 1000, 500);
  eyes.level(1100, 1);
  TEST_ASSERT_EQUAL_STRING("fast_blink", toString(eyes.pattern()));
  eyes.level(1500, 1);
  TEST_ASSERT_EQUAL_STRING("slow_pulse", toString(eyes.pattern()));
  eyes.clear(EyeLayer::kAssistant);
  TEST_ASSERT_EQUAL_STRING("steady", toString(eyes.pattern()));
  eyes.set(EyeLayer::kReaction, EyePattern::kOff);
  TEST_ASSERT_EQUAL(0, static_cast<int>(eyes.level(2000, 1)));
}

void test_quiet_hours_dim_or_switch_off() {
  Eyes eyes;
  eyes.set(EyeLayer::kRest, EyePattern::kSteady);
  eyes.configure(true);
  TEST_ASSERT_EQUAL_FLOAT(0.1f, eyes.level(0, 0.1f));
  eyes.configure(false);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, eyes.level(0, 0.1f));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, eyes.level(0, 1.0f));
}

void test_names_round_trip() {
  for (const char* name : {"off", "steady", "slow_pulse", "fast_blink", "double_blink"}) {
    TEST_ASSERT_EQUAL_STRING(name, toString(*eyePatternFromString(name)));
  }
  TEST_ASSERT_FALSE(eyePatternFromString("red").has_value());
  TEST_ASSERT_FALSE(eyePatternFromString(nullptr).has_value());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_patterns_are_distinguishable_with_and_without_pwm);
  RUN_TEST(test_the_highest_layer_wins_and_effects_expire);
  RUN_TEST(test_quiet_hours_dim_or_switch_off);
  RUN_TEST(test_names_round_trip);
  return UNITY_END();
}
