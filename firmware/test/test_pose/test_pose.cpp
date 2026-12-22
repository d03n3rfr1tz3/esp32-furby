#include <unity.h>

#include "../support/fake_motion.h"
#include "furby_pose/sequencer.h"

using namespace furby;

namespace {

struct Rig {
  FakeMotion motion;
  PoseTable poses;
  AnimationLibrary library;
  Sequencer sequencer{motion, poses, library};
  TalkAnimator talk{motion, poses};
  Millis now = 1000;

  Rig() {
    int step = 10;
    for (const char* name : {"home", "sleep", "eyes_open", "eyes_closed", "mouth_open",
                             "mouth_closed", "ears_up", "ears_down", "lean_forward", "lean_back"}) {
      poses.set(name, step += 10);
    }
  }
  void run(Millis duration) {
    for (Millis i = 0; i < duration; i += 10) {
      now += 10;
      motion.advance(10);
      sequencer.tick(now);
    }
  }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_blink_closes_and_opens_the_eyes() {
  Rig rig;
  TEST_ASSERT_TRUE(rig.sequencer.play("blink", AnimationPriority::kIdle));
  rig.run(1000);
  TEST_ASSERT_FALSE(rig.sequencer.playing());
  TEST_ASSERT_EQUAL(2, rig.motion.moves.size());
  TEST_ASSERT_EQUAL(*rig.poses.step("eyes_closed"), rig.motion.moves[0]);
  TEST_ASSERT_EQUAL(*rig.poses.step("eyes_open"), rig.motion.moves[1]);
}

void test_repeats_and_holds() {
  Rig rig;
  JsonDocument document;
  deserializeJson(document, R"({"wave":{"repeat":3,"frames":[["ears_up",200],["ears_down",0]]}})");
  TEST_ASSERT_EQUAL_STRING("", rig.library.fromJson(document.as<JsonObjectConst>()).c_str());
  rig.sequencer.play("wave", AnimationPriority::kCommand);
  rig.run(250);
  TEST_ASSERT_EQUAL_MESSAGE(1, rig.motion.moves.size(), "still holding");
  rig.run(3000);
  TEST_ASSERT_EQUAL(6, rig.motion.moves.size());
}

void test_priority_decides_who_interrupts() {
  Rig rig;
  rig.sequencer.play("yawn", AnimationPriority::kReaction);
  rig.run(50);
  TEST_ASSERT_FALSE(rig.sequencer.play("blink", AnimationPriority::kIdle));
  TEST_ASSERT_EQUAL_STRING("yawn", rig.sequencer.current().c_str());
  TEST_ASSERT_TRUE(rig.sequencer.play("startle", AnimationPriority::kReaction));
  rig.run(20);
  TEST_ASSERT_EQUAL(*rig.poses.step("eyes_open"), rig.motion.moves.back());
}

void test_uncalibrated_poses_are_skipped() {
  Rig rig;
  rig.poses.set("eyes_closed", std::nullopt);
  TEST_ASSERT_TRUE(rig.sequencer.play("blink", AnimationPriority::kIdle));
  rig.run(1000);
  TEST_ASSERT_EQUAL(1, rig.motion.moves.size());
  rig.poses.set("eyes_open", std::nullopt);
  TEST_ASSERT_FALSE(rig.sequencer.play("blink", AnimationPriority::kIdle));
  TEST_ASSERT_FALSE(rig.sequencer.play("no_such_animation", AnimationPriority::kIdle));
}

void test_every_built_in_animation_uses_known_poses() {
  const PoseTable poses;
  const AnimationLibrary library;
  for (const char* name : {"blink", "nod", "shake", "yawn", "dance", "startle", "sneeze"}) {
    TEST_ASSERT_NOT_NULL_MESSAGE(library.find(name), name);
  }
  for (const Animation& animation : library.all()) {
    for (const Keyframe& frame : animation.frames) {
      TEST_ASSERT_EQUAL_MESSAGE(1, poses.all().count(frame.pose), frame.pose.c_str());
    }
  }
}

void test_a_fault_ends_the_animation() {
  Rig rig;
  rig.sequencer.play("dance", AnimationPriority::kCommand);
  rig.run(20);
  rig.motion.current.state = MotionState::kFault;
  rig.run(20);
  TEST_ASSERT_FALSE(rig.sequencer.playing());
  rig.motion.current.state = MotionState::kIdle;
  rig.motion.accept = false;
  rig.sequencer.play("dance", AnimationPriority::kCommand);
  rig.run(20);
  TEST_ASSERT_FALSE_MESSAGE(rig.sequencer.playing(), "an unhomed motor plays nothing");
}

void test_pose_table_round_trip_and_rejection() {
  PoseTable poses;
  poses.set("eyes_open", 123);
  poses.set("wink", 7);
  JsonDocument document;
  poses.toJson(document.to<JsonObject>());
  PoseTable copy;
  TEST_ASSERT_EQUAL_STRING("", copy.fromJson(document.as<JsonObjectConst>()).c_str());
  TEST_ASSERT_EQUAL(123, *copy.step("eyes_open"));
  TEST_ASSERT_EQUAL(7, *copy.step("wink"));
  TEST_ASSERT_FALSE(copy.calibrated("sleep"));
  for (const char* bad :
       {R"({"Bad Name":1})", R"({"home":-1})", R"({"home":"x"})", R"({"home":99999})"}) {
    deserializeJson(document, bad);
    TEST_ASSERT_FALSE_MESSAGE(copy.fromJson(document.as<JsonObjectConst>()).empty(), bad);
  }
  TEST_ASSERT_EQUAL_MESSAGE(123, *copy.step("eyes_open"), "a bad document changes nothing");
}

void test_animation_documents_are_checked() {
  AnimationLibrary library;
  JsonDocument document;
  for (const char* bad :
       {R"({"x":{}})", R"({"x":{"frames":[]}})", R"({"x":{"frames":[["home"]]}})",
        R"({"x":{"repeat":0,"frames":[["home",1]]}})", R"({"x":{"frames":[["home",-5]]}})",
        R"({"x":{"frames":[["home",99999999]]}})", R"({"X!":{"frames":[["home",1]]}})"}) {
    deserializeJson(document, bad);
    TEST_ASSERT_FALSE_MESSAGE(library.fromJson(document.as<JsonObjectConst>()).empty(), bad);
  }
  library.toJson(document.to<JsonObject>());
  TEST_ASSERT_EQUAL_STRING("", library.fromJson(document.as<JsonObjectConst>()).c_str());
}

void test_the_mouth_follows_loudness_and_closes_at_the_end() {
  Rig rig;
  for (int i = 0; i < 300; ++i) {
    rig.now += 10;
    rig.motion.advance(10);
    rig.talk.tick(rig.now, true, (i / 20) % 2 == 0 ? 0.5f : 0.05f);
  }
  TEST_ASSERT_GREATER_THAN(6, rig.motion.moves.size());
  rig.talk.tick(rig.now += 200, false, 0);
  TEST_ASSERT_EQUAL(*rig.poses.step("mouth_closed"), rig.motion.moves.back());
}

void test_silence_does_not_move_the_mouth() {
  Rig rig;
  for (int i = 0; i < 300; ++i) rig.talk.tick(rig.now += 10, true, 0.0f);
  TEST_ASSERT_EQUAL(0, rig.motion.moves.size());
}

void test_the_mouth_slows_down_as_the_budget_fills() {
  size_t moves[2];
  for (int i = 0; i < 2; ++i) {
    Rig rig;
    rig.motion.current.load = i == 0 ? 0.0f : 0.7f;
    for (int t = 0; t < 3000; ++t) {
      rig.motion.advance(10);
      rig.talk.tick(rig.now += 10, true, (t / 15) % 2 == 0 ? 0.5f : 0.05f);
    }
    moves[i] = rig.motion.moves.size();
  }
  TEST_ASSERT_LESS_THAN(moves[0] / 3, moves[1]);
  TEST_ASSERT_GREATER_THAN(0, moves[1]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_blink_closes_and_opens_the_eyes);
  RUN_TEST(test_repeats_and_holds);
  RUN_TEST(test_priority_decides_who_interrupts);
  RUN_TEST(test_uncalibrated_poses_are_skipped);
  RUN_TEST(test_every_built_in_animation_uses_known_poses);
  RUN_TEST(test_a_fault_ends_the_animation);
  RUN_TEST(test_pose_table_round_trip_and_rejection);
  RUN_TEST(test_animation_documents_are_checked);
  RUN_TEST(test_the_mouth_follows_loudness_and_closes_at_the_end);
  RUN_TEST(test_silence_does_not_move_the_mouth);
  RUN_TEST(test_the_mouth_slows_down_as_the_budget_fills);
  return UNITY_END();
}
