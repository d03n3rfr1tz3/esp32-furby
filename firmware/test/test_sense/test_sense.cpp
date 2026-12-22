#include <unity.h>

#include <cmath>
#include <vector>

#include "furby_core/random.h"
#include "furby_sense/button.h"
#include "furby_sense/light_sensor.h"
#include "furby_sense/power_monitor.h"

using namespace furby;

namespace {

struct ButtonRig {
  Button button;
  Millis now = 1000;
  std::vector<Gesture> seen;

  explicit ButtonRig(int stroke_count = 0) {
    ButtonTiming timing;
    timing.stroke_count = stroke_count;
    button.configure(timing);
    hold(false, 100);
  }
  void hold(bool closed, Millis duration) {
    for (Millis i = 0; i < duration; ++i) {
      const Gesture g = button.update(++now, closed);
      if (g != Gesture::kNone) seen.push_back(g);
    }
  }
  void expect(std::vector<Gesture> expected) {
    TEST_ASSERT_EQUAL(expected.size(), seen.size());
    for (size_t i = 0; i < expected.size(); ++i) {
      TEST_ASSERT_EQUAL_STRING(toString(expected[i]), toString(seen[i]));
    }
  }
};

struct LightRig {
  LightSensor sensor;
  Random noise{7};
  Millis now = 1000;
  int brighter = 0;
  int darker = 0;

  void feed(float level, Millis duration, float noise_level = 0.004f) {
    for (Millis i = 0; i < duration; i += 20) {
      now += 20;
      const float n = (static_cast<float>(noise.between(0, 2000)) / 1000.0f - 1.0f) * noise_level;
      const LightEvent event = sensor.update(now, level + n);
      brighter += event == LightEvent::kBrighter ? 1 : 0;
      darker += event == LightEvent::kDarker ? 1 : 0;
    }
  }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_short_press() {
  ButtonRig rig;
  rig.hold(true, 100);
  rig.hold(false, 1000);
  rig.expect({Gesture::kPress, Gesture::kShortPress});
}

void test_long_press_fires_while_held_and_only_once() {
  ButtonRig rig;
  rig.hold(true, 850);
  rig.expect({Gesture::kPress, Gesture::kLongPress});
  rig.hold(true, 5000);
  rig.hold(false, 1000);
  rig.expect({Gesture::kPress, Gesture::kLongPress});
}

void test_multi_press_reports_the_count() {
  ButtonRig rig;
  for (int i = 0; i < 4; ++i) {
    rig.hold(true, 80);
    rig.hold(false, 80);
  }
  rig.hold(false, 1000);
  rig.expect({Gesture::kPress, Gesture::kMultiPress});
  TEST_ASSERT_EQUAL(4, rig.button.count());
}

void test_stroke_is_told_apart_from_a_single_press() {
  ButtonRig rig(3);
  for (int i = 0; i < 6; ++i) {
    rig.hold(true, 60);
    rig.hold(false, 100);
  }
  rig.hold(false, 1000);
  rig.expect({Gesture::kPress, Gesture::kStroke});
  rig.seen.clear();
  rig.hold(true, 100);
  rig.hold(false, 1000);
  rig.expect({Gesture::kPress, Gesture::kShortPress});
}

void test_slow_presses_are_no_stroke() {
  ButtonRig rig(3);
  for (int i = 0; i < 3; ++i) {
    rig.hold(true, 60);
    rig.hold(false, 1500);
  }
  rig.expect({Gesture::kPress, Gesture::kShortPress, Gesture::kPress, Gesture::kShortPress,
              Gesture::kPress, Gesture::kShortPress});
}

void test_bounce_and_glitches_are_ignored() {
  ButtonRig rig;
  for (int i = 0; i < 200; ++i) {
    rig.hold(true, 5);
    rig.hold(false, 25);
  }
  rig.expect({});
  for (int i = 0; i < 5; ++i) {
    rig.hold(true, 3);
    rig.hold(false, 3);
  }
  rig.hold(true, 100);
  for (int i = 0; i < 5; ++i) {
    rig.hold(false, 3);
    rig.hold(true, 3);
  }
  rig.hold(false, 1000);
  rig.expect({Gesture::kPress, Gesture::kShortPress});
}

void test_a_switch_closed_at_power_up_is_no_event() {
  Button button;
  button.configure({});
  Millis now = 0;
  for (int i = 0; i < 3000; ++i) {
    TEST_ASSERT_EQUAL(static_cast<int>(Gesture::kNone),
                      static_cast<int>(button.update(++now, true)));
  }
}

void test_covering_the_sensor_fires_darker_once() {
  LightRig rig;
  rig.feed(0.5f, 5000);
  rig.feed(0.1f, 5000);
  TEST_ASSERT_EQUAL(1, rig.darker);
  TEST_ASSERT_EQUAL(0, rig.brighter);
}

void test_switching_the_light_on_fires_brighter_once() {
  LightRig rig;
  rig.feed(0.05f, 5000);
  TEST_ASSERT_TRUE(rig.sensor.dark());
  rig.feed(0.6f, 5000);
  TEST_ASSERT_EQUAL(1, rig.brighter);
  TEST_ASSERT_EQUAL(0, rig.darker);
  TEST_ASSERT_FALSE(rig.sensor.dark());
}

void test_a_sunset_fires_nothing() {
  LightRig rig;
  const int kSeconds = 20 * 60;  // much faster than a real one
  for (int s = 0; s < kSeconds; ++s) {
    rig.feed(0.8f * (1.0f - static_cast<float>(s) / kSeconds), 1000);
  }
  TEST_ASSERT_EQUAL(0, rig.brighter + rig.darker);
  TEST_ASSERT_TRUE(rig.sensor.dark());
}

void test_noise_at_a_fixed_level_fires_nothing() {
  LightRig rig;
  for (float level : {0.02f, 0.1f, 0.5f, 0.95f}) {
    rig.feed(level, 3000);
    rig.brighter = rig.darker = 0;
    rig.feed(level, 600000, 0.02f);
    TEST_ASSERT_EQUAL(0, rig.brighter + rig.darker);
  }
}

void test_dark_state_has_hysteresis_and_a_duration() {
  LightRig rig;
  rig.feed(0.5f, 1000);
  rig.feed(0.05f, 3000);
  TEST_ASSERT_TRUE(rig.sensor.dark());
  TEST_ASSERT_GREATER_THAN(2000, rig.sensor.darkFor(rig.now));
  rig.feed(0.11f, 3000);
  TEST_ASSERT_TRUE(rig.sensor.dark());
  rig.feed(0.2f, 3000);
  TEST_ASSERT_EQUAL(0, rig.sensor.darkFor(rig.now));
}

void test_dock_change_is_seen_within_a_second() {
  PowerMonitor power;
  power.configure({}, true);
  Millis now = 0;
  power.updateDock(now, true);
  TEST_ASSERT_TRUE(power.docked());
  Millis took = 0;
  while (!power.updateDock(++now, false)) TEST_ASSERT_LESS_THAN(1000, ++took);
  TEST_ASSERT_FALSE(power.docked());
}

void test_unwired_dock_uses_the_assumption() {
  PowerMonitor power;
  Settings::Sense config;
  power.configure(config, false);
  TEST_ASSERT_FALSE(power.docked());
  TEST_ASSERT_FALSE(power.updateDock(5000, true));
  config.dock_assumed = DockAssumption::kDocked;
  power.configure(config, false);
  TEST_ASSERT_TRUE(power.docked());
}

void test_low_battery_fires_once_and_ignores_motor_dips() {
  PowerMonitor power;
  power.configure({}, true);
  Millis now = 0;
  int fired = 0;
  const auto feed = [&](float volts, Millis duration) {
    for (Millis i = 0; i < duration; i += 50) {
      fired += power.updateBattery(now += 50, volts / 3.2f) ? 1 : 0;
    }
  };
  feed(4.0f, 10000);
  for (int i = 0; i < 10; ++i) {
    feed(3.0f, 500);
    feed(4.0f, 5000);
  }
  TEST_ASSERT_EQUAL(0, fired);
  feed(3.4f, 120000);
  TEST_ASSERT_EQUAL(1, fired);
  TEST_ASSERT_TRUE(power.batteryLow());
  feed(3.9f, 60000);
  TEST_ASSERT_FALSE(power.batteryLow());
  feed(0.0f, 60000);
  TEST_ASSERT_EQUAL_MESSAGE(2, fired + 1, "no cell connected is not a flat battery");
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_short_press);
  RUN_TEST(test_long_press_fires_while_held_and_only_once);
  RUN_TEST(test_multi_press_reports_the_count);
  RUN_TEST(test_stroke_is_told_apart_from_a_single_press);
  RUN_TEST(test_slow_presses_are_no_stroke);
  RUN_TEST(test_bounce_and_glitches_are_ignored);
  RUN_TEST(test_a_switch_closed_at_power_up_is_no_event);
  RUN_TEST(test_covering_the_sensor_fires_darker_once);
  RUN_TEST(test_switching_the_light_on_fires_brighter_once);
  RUN_TEST(test_a_sunset_fires_nothing);
  RUN_TEST(test_noise_at_a_fixed_level_fires_nothing);
  RUN_TEST(test_dark_state_has_hysteresis_and_a_duration);
  RUN_TEST(test_dock_change_is_seen_within_a_second);
  RUN_TEST(test_unwired_dock_uses_the_assumption);
  RUN_TEST(test_low_battery_fires_once_and_ignores_motor_dips);
  return UNITY_END();
}
