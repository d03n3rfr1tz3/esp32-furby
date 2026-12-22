#include <unity.h>

#include <set>
#include <string>

#include "furby_ir/codec.h"
#include "furby_persona/idle.h"
#include "furby_persona/mode.h"
#include "furby_persona/reactions.h"
#include "furby_pose/animations.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

std::string load(ReactionTable& table, const char* json) {
  JsonDocument document;
  deserializeJson(document, json);
  return table.fromJson(document.as<JsonArrayConst>());
}

IdleBehaviour::Situation relaxed() {
  IdleBehaviour::Situation situation;
  situation.may_move = true;
  return situation;
}

}  // namespace

void test_modes_round_trip_and_cycle() {
  Mode mode = Mode::kNormal;
  for (int i = 0; i < 3; ++i) {
    TEST_ASSERT_TRUE(modeFromString(toString(mode)) == mode);
    mode = nextMode(mode);
  }
  TEST_ASSERT_TRUE(mode == Mode::kNormal);
  TEST_ASSERT_FALSE(modeFromString("grumpy").has_value());
  TEST_ASSERT_FALSE(modeFromString(nullptr).has_value());
}

void test_evil_eyes_are_lit_at_rest_and_states_are_distinct() {
  TEST_ASSERT_TRUE(eyeTable(Mode::kEvil).rest == EyePattern::kSteady);
  TEST_ASSERT_TRUE(eyeTable(Mode::kNormal).rest == EyePattern::kOff);
  for (const Mode mode : kModes) {
    const EyeTable& table = eyeTable(mode);
    const EyePattern listening = eyePatternFor(table, AssistState::kListening);
    const EyePattern thinking = eyePatternFor(table, AssistState::kThinking);
    TEST_ASSERT_TRUE(listening != thinking);
    TEST_ASSERT_TRUE(table.error != listening && table.error != thinking);
    TEST_ASSERT_TRUE(listening != table.rest || table.flicker_on_listening);
  }
}

void test_reaction_depends_on_the_mode() {
  ReactionTable table;
  TEST_ASSERT_EQUAL_STRING("giggle", table.match("back.stroke", Mode::kCute, 0)->animation.c_str());
  TEST_ASSERT_EQUAL_STRING("shake",
                           table.match("back.stroke", Mode::kEvil, 5000)->animation.c_str());
  TEST_ASSERT_EQUAL_STRING("nod",
                           table.match("back.stroke", Mode::kNormal, 10000)->animation.c_str());
  TEST_ASSERT_NULL(table.match("nose.press", Mode::kNormal, 60000));
}

void test_poking_is_rate_limited() {
  ReactionTable table;
  int reactions = 0;
  for (Millis now = 0; now < 5000; now += 500) {
    reactions += table.match("tummy.press", Mode::kNormal, now) != nullptr ? 1 : 0;
  }
  TEST_ASSERT_EQUAL(2, reactions);  // at 0 s and 3 s
}

void test_different_triggers_share_the_minimum_gap() {
  ReactionTable table;
  TEST_ASSERT_NOT_NULL(table.match("tummy.press", Mode::kNormal, 0));
  TEST_ASSERT_NULL(table.match("tilt.tipped", Mode::kNormal, 1000));
  TEST_ASSERT_NOT_NULL(table.match("tilt.tipped", Mode::kNormal, 1500));
}

void test_infrared_falls_back_to_any() {
  ReactionTable table;
  TEST_ASSERT_EQUAL_STRING("startle", table.match("ir.joke", Mode::kNormal, 0)->animation.c_str());
  TEST_ASSERT_TRUE(table.match("ir.hello1", Mode::kNormal, 5000)->ir >= 0);
}

void test_table_is_editable_and_round_trips() {
  ReactionTable table;
  TEST_ASSERT_EQUAL_STRING("",
                           load(table, R"([{"on":"tummy.press","phrase":"RaidLog","set_mode":"evil",
                           "eyes":"steady","ir":"joke","cooldown_ms":0}])")
                               .c_str());
  JsonDocument document;
  table.toJson(document.to<JsonArray>());
  ReactionTable copy;
  TEST_ASSERT_EQUAL_STRING("", copy.fromJson(document.as<JsonArrayConst>()).c_str());
  const Reaction* reaction = copy.match("tummy.press", Mode::kCute, 0);
  TEST_ASSERT_EQUAL_STRING("RaidLog", reaction->phrase.c_str());
  TEST_ASSERT_EQUAL_STRING("evil", reaction->set_mode.c_str());
  TEST_ASSERT_EQUAL_STRING("joke", irMessageName(reaction->ir));
  TEST_ASSERT_TRUE(reaction->eyes == EyePattern::kSteady);
  TEST_ASSERT_NULL(copy.match("back.stroke", Mode::kCute, 5000));
}

void test_bad_tables_are_refused_and_change_nothing() {
  ReactionTable table;
  for (const char* bad :
       {R"({"on":"x"})", R"([{}])", R"([{"on":5}])", R"([{"on":"a","mode":"sad"}])",
        R"([{"on":"a","eyes":"green"}])", R"([{"on":"a","ir":"bonjour"}])",
        R"([{"on":"a","cooldown_ms":-1}])", R"([{"on":"a","animation":"Bad Name"}])",
        R"([{"on":"a","set_mode":"other"}])", R"([{"on":"a","sound":"beep"}])", R"([5])"}) {
    TEST_ASSERT_TRUE_MESSAGE(!load(table, bad).empty(), bad);
  }
  TEST_ASSERT_NOT_NULL(table.match("tummy.press", Mode::kNormal, 0));
}

void test_built_in_reactions_use_existing_animations() {
  ReactionTable table;
  const AnimationLibrary library;
  JsonDocument document;
  table.toJson(document.to<JsonArray>());
  TEST_ASSERT_GREATER_THAN(10, document.size());
  for (const JsonVariantConst entry : document.as<JsonArrayConst>()) {
    const char* name = entry["animation"];
    if (name != nullptr) TEST_ASSERT_NOT_NULL_MESSAGE(library.find(name), name);
  }
}

void test_idle_moves_at_irregular_intervals() {
  IdleBehaviour idle(42);
  const AnimationLibrary library;
  std::set<Millis> gaps;
  Millis last = 0;
  int moves = 0;
  for (Millis now = 0; now < 3600000; now += 100) {
    const char* animation = idle.tick(now, relaxed());
    if (animation == nullptr) continue;
    TEST_ASSERT_NOT_NULL(library.find(animation));
    const Millis gap = now - last;
    TEST_ASSERT_GREATER_OR_EQUAL(15000, gap);
    TEST_ASSERT_LESS_OR_EQUAL(60200, gap);
    gaps.insert(gap);
    last = now;
    ++moves;
  }
  TEST_ASSERT_GREATER_THAN(60, moves);
  TEST_ASSERT_GREATER_THAN(moves / 2, gaps.size());
}

void test_idle_is_rarer_when_undocked() {
  const auto movesInAnHour = [](int slowdown) {
    IdleBehaviour idle(42);
    auto situation = relaxed();
    situation.slowdown = slowdown;
    int moves = 0;
    for (Millis now = 0; now < 3600000; now += 100) moves += idle.tick(now, situation) ? 1 : 0;
    return moves;
  };
  TEST_ASSERT_LESS_THAN(movesInAnHour(1) / 3, movesInAnHour(4));
}

void test_quiet_hours_keep_it_still() {
  IdleBehaviour idle(1);
  IdleBehaviour::Situation situation;
  for (Millis now = 0; now < 600000; now += 100) TEST_ASSERT_NULL(idle.tick(now, situation));
}

void test_sleeps_in_the_dark_and_wakes_with_light_or_touch() {
  IdleBehaviour idle(1);
  auto situation = relaxed();
  situation.dark_for = 59999;
  TEST_ASSERT_NULL(idle.tick(1000, situation));
  situation.dark_for = 60000;
  TEST_ASSERT_EQUAL_STRING("fall_asleep", idle.tick(1100, situation));
  TEST_ASSERT_TRUE(idle.asleep());
  for (Millis now = 1200; now < 600000; now += 100) {
    situation.dark_for += 100;
    TEST_ASSERT_NULL(idle.tick(now, situation));
  }
  TEST_ASSERT_TRUE(idle.disturb(600000));  // touched in the dark
  TEST_ASSERT_EQUAL_STRING("wake_up", idle.tick(600800, situation));
  TEST_ASSERT_FALSE(idle.asleep());
  TEST_ASSERT_NULL(idle.tick(600900, situation));  // and does not doze off at once
  situation.dark_for += 61000;
  TEST_ASSERT_EQUAL_STRING("fall_asleep", idle.tick(661000, situation));
  situation.dark_for = 0;
  TEST_ASSERT_NULL(idle.tick(661100, situation));
  TEST_ASSERT_EQUAL_STRING("wake_up", idle.tick(661900, situation));
}

void test_sleep_pose_waits_for_permission_to_move() {
  IdleBehaviour idle(1);
  IdleBehaviour::Situation situation;
  situation.dark_for = 60000;
  TEST_ASSERT_NULL(idle.tick(0, situation));
  TEST_ASSERT_TRUE(idle.asleep());
  situation.may_move = true;
  TEST_ASSERT_EQUAL_STRING("fall_asleep", idle.tick(100, situation));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_modes_round_trip_and_cycle);
  RUN_TEST(test_evil_eyes_are_lit_at_rest_and_states_are_distinct);
  RUN_TEST(test_reaction_depends_on_the_mode);
  RUN_TEST(test_poking_is_rate_limited);
  RUN_TEST(test_different_triggers_share_the_minimum_gap);
  RUN_TEST(test_infrared_falls_back_to_any);
  RUN_TEST(test_table_is_editable_and_round_trips);
  RUN_TEST(test_bad_tables_are_refused_and_change_nothing);
  RUN_TEST(test_built_in_reactions_use_existing_animations);
  RUN_TEST(test_idle_moves_at_irregular_intervals);
  RUN_TEST(test_idle_is_rarer_when_undocked);
  RUN_TEST(test_quiet_hours_keep_it_still);
  RUN_TEST(test_sleeps_in_the_dark_and_wakes_with_light_or_touch);
  RUN_TEST(test_sleep_pose_waits_for_permission_to_move);
  return UNITY_END();
}
