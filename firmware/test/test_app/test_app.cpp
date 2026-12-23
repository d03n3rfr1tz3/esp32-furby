// The whole behaviour layer against fakes: what happens when someone presses, speaks, switches the
// light off or lets Home Assistant raise an alarm.
#include <unity.h>

#include <algorithm>
#include <string>

#include "../support/fake_hardware.h"
#include "../support/fake_motion.h"
#include "../support/fake_mqtt.h"
#include "../support/memory_blobs.h"
#include "furby_app/app.h"
#include "furby_app/web_api.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

constexpr const char* kBase = "furby/furby/";

struct Rig {
  FakeHardware hardware;
  FakeMotion motion;
  Playback playback;
  Capture capture;
  AssistPort assist;
  FakeMqtt mqtt;
  MemoryBlobs blobs;
  ConfigStore store{blobs};
  Settings settings;
  App app{{hardware, motion, playback, capture, assist, mqtt, store}, {"Furby", "1.0"}, 7};
  Millis now = 1000;

  Rig() {
    settings.motion.enabled = true;
    settings.audio.mic = MicKind::kI2s;
    settings.pins.i2s_bclk = 21;
    settings.pins.i2s_ws = 22;
    settings.pins.i2s_din = 23;
    settings.pins.tilt = 36;
    settings.pins.dock = 39;
    hardware.setTime(12);
    hardware.inputs.light = 0.5f;
    hardware.inputs.battery_volts = 1.2f;
    hardware.inputs.dock = true;
  }
  void start() {
    int step = 10;
    PoseTable poses;
    JsonDocument document;
    for (const auto& pose : poses.all()) {
      poses.set(pose.first, step);
      step += 10;
    }
    poses.toJson(document.to<JsonObject>());
    store.save("poses", document);
    app.begin(settings, now);
    app.onMqttConnection(true);
    run(1500);
  }
  void run(Millis duration) {
    int16_t block[kBlockSamples];
    for (const Millis end = now + duration; now < end; now += 10) {
      motion.advance(10);
      app.tick(now);
      if (now % 16 < 10) playback.render(block, kBlockSamples);
    }
  }
  void command(const std::string& control, const std::string& payload) {
    app.onMqttMessage(kBase + ("set/" + control), payload);
    run(300);
  }
  JsonDocument read(const std::string& topic) const {
    JsonDocument document;
    const auto* message = mqtt.last(kBase + topic);
    if (message != nullptr) deserializeJson(document, message->payload);
    return document;
  }
  std::string state(const char* key) const { return read("state")[key].as<std::string>(); }
  int events(const char* name) const { return mqtt.count(std::string(kBase) + "event/" + name); }
  void press(bool Inputs::*which, Millis duration) {
    hardware.inputs.*which = true;
    run(duration);
    hardware.inputs.*which = false;
  }
  int step(const char* pose) { return *app.poses().step(pose); }
  bool movedTo(const char* pose) {
    return std::count(motion.moves.begin(), motion.moves.end(), step(pose)) > 0;
  }
  WebReply web(const char* method, const char* path, const char* body = "") {
    WebReply reply = handleWebRequest(app, method, path, body);
    std::string piece;
    while (reply.more && reply.more(piece)) {
      TEST_ASSERT_LESS_THAN(1024, piece.size());  // one piece is all that has to fit into memory
      reply.body += piece;
    }
    return reply;
  }
};

}  // namespace

void test_tummy_talks_when_home_assistant_is_there_and_giggles_otherwise() {
  Rig rig;
  rig.start();
  rig.press(&Inputs::tummy, 100);
  TEST_ASSERT_FALSE(rig.assist.takeTalk());
  rig.run(1000);
  TEST_ASSERT_TRUE(rig.movedTo("mouth_open"));  // giggle

  rig.run(5000);
  rig.motion.moves.clear();
  rig.assist.setState(AssistState::kIdle);
  rig.run(100);
  rig.press(&Inputs::tummy, 60);
  TEST_ASSERT_TRUE(rig.assist.takeTalk());
  rig.run(1000);
  TEST_ASSERT_FALSE(rig.movedTo("mouth_open"));
  TEST_ASSERT_GREATER_OR_EQUAL(4, rig.events("touched"));  // still reported
}

void test_conversation_states_show_in_eyes_and_body() {
  Rig rig;
  rig.settings.behaviour.diagnostics_s = 1;
  rig.start();
  rig.assist.setState(AssistState::kIdle);
  rig.run(200);
  TEST_ASSERT_EQUAL_FLOAT(0, rig.hardware.eyes);
  rig.assist.setState(AssistState::kListening);
  rig.run(20);
  TEST_ASSERT_EQUAL_FLOAT(1, rig.hardware.eyes);
  rig.run(500);
  TEST_ASSERT_TRUE(rig.movedTo("ears_up"));
  rig.assist.report(AssistEvent::Kind::kError, "no-answer");
  rig.assist.setState(AssistState::kIdle);
  float lowest = 1;
  float highest = 0;
  for (int i = 0; i < 100; ++i) {
    rig.run(10);
    lowest = std::min(lowest, rig.hardware.eyes);
    highest = std::max(highest, rig.hardware.eyes);
  }
  TEST_ASSERT_EQUAL_FLOAT(0, lowest);
  TEST_ASSERT_EQUAL_FLOAT(1, highest);
  TEST_ASSERT_EQUAL_STRING("no-answer",
                           rig.read("diagnostics")["assistant_error"].as<const char*>());
}

void test_at_night_feedback_is_visual_only() {
  Rig rig;
  rig.hardware.setTime(23);
  rig.start();
  rig.assist.setState(AssistState::kIdle);
  rig.run(100);
  rig.assist.setState(AssistState::kListening);
  rig.run(1000);
  TEST_ASSERT_EQUAL_FLOAT(1, rig.hardware.eyes);
  TEST_ASSERT_EQUAL(0, rig.motion.moves.size());
  TEST_ASSERT_EQUAL(0, rig.motion.homings);  // even homing waits for the morning
  rig.assist.setState(AssistState::kSpeaking);
  float darkest = 1;
  float brightest = 0;
  for (int i = 0; i < 150; ++i) {
    rig.run(10);
    darkest = std::min(darkest, rig.hardware.eyes);
    brightest = std::max(brightest, rig.hardware.eyes);
  }
  TEST_ASSERT_EQUAL_FLOAT(0, darkest);
  TEST_ASSERT_EQUAL_FLOAT(1, brightest);  // the mouth is still, so the eyes have to say it
  rig.hardware.setTime(8);
  rig.run(100);
  TEST_ASSERT_EQUAL(1, rig.motion.homings);
}

void test_announcements_follow_quiet_hours_and_alarms_do_not() {
  Rig rig;
  rig.hardware.setTime(21, 59);
  rig.start();
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
  rig.hardware.setTime(22);
  rig.run(20);
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());

  rig.command("speak_hint", R"({"priority":"alarm","animation":"dance"})");
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
  TEST_ASSERT_TRUE(rig.assist.takeInterrupt());
  rig.assist.setState(AssistState::kIdle);
  rig.assist.setState(AssistState::kAnnouncing);
  rig.run(1000);
  TEST_ASSERT_TRUE(rig.movedTo("lean_forward"));
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());  // one alarm, one announcement
  rig.command("speak_hint", R"({"priority":"alarm"})");
  rig.command("speak_hint", R"({"priority":"normal"})");  // from a phrase overtaken by the alarm
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
  rig.run(20100);
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());  // or none, if it never came
}

void test_wake_word_only_on_the_dock() {
  Rig rig;
  rig.start();
  TEST_ASSERT_TRUE(rig.assist.wakeWordWanted());
  rig.hardware.inputs.dock = false;
  rig.run(900);
  TEST_ASSERT_FALSE(rig.assist.wakeWordWanted());
  TEST_ASSERT_FALSE(rig.motion.docked);
  TEST_ASSERT_EQUAL_STRING("OFF", rig.state("docked").c_str());
  TEST_ASSERT_EQUAL_STRING("undocked",
                           rig.read("event/dock_changed")["event_type"].as<const char*>());
}

void test_evil_mode_lights_the_eyes_persists_and_asks_for_its_phrase() {
  Rig rig;
  rig.start();
  rig.command("mode", "evil");
  TEST_ASSERT_EQUAL_FLOAT(1, rig.hardware.eyes);
  TEST_ASSERT_EQUAL_STRING("evil", rig.state("mode").c_str());
  TEST_ASSERT_EQUAL_STRING("Mode", rig.read("event/phrase_requested")["phrase"].as<const char*>());
  TEST_ASSERT_EQUAL_STRING("normal", rig.read("event/mode_changed")["from"].as<const char*>());
  App reborn({rig.hardware, rig.motion, rig.playback, rig.capture, rig.assist, rig.mqtt, rig.store},
             {"Furby", "1.0"}, 1);
  reborn.begin(rig.settings, 0);
  TEST_ASSERT_TRUE(reborn.mode() == Mode::kEvil);
  TEST_ASSERT_FALSE(rig.assist.takeRenewal());
  rig.command("voice_changed", "");
  TEST_ASSERT_TRUE(rig.assist.takeRenewal());
  rig.command("mode", "normal");
  TEST_ASSERT_EQUAL_FLOAT(0, rig.hardware.eyes);
}

void test_long_tongue_press_changes_the_mode() {
  Rig rig;
  rig.start();
  rig.press(&Inputs::tongue, 1000);
  TEST_ASSERT_TRUE(rig.app.mode() == Mode::kCute);
}

void test_eyes_can_be_switched_from_home_assistant() {
  Rig rig;
  rig.start();
  rig.command("eyes", "ON");
  TEST_ASSERT_EQUAL_FLOAT(1, rig.hardware.eyes);
  TEST_ASSERT_EQUAL_STRING("ON", rig.state("eyes").c_str());
  rig.command("eyes", "OFF");
  TEST_ASSERT_EQUAL_FLOAT(0, rig.hardware.eyes);
  rig.command("eyes", "purple");
  TEST_ASSERT_EQUAL_STRING("OFF", rig.state("eyes").c_str());
}

void test_schedule_is_configurable_and_survives() {
  Rig rig;
  rig.start();
  rig.command("speech_to", "11:30");
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());
  TEST_ASSERT_EQUAL_STRING("11:30", rig.state("speech_to").c_str());
  TEST_ASSERT_TRUE(rig.blobs.blobs["settings"].find("11:30") != std::string::npos);
  rig.command("speech_to", "25:00");
  TEST_ASSERT_EQUAL_STRING("11:30", rig.state("speech_to").c_str());
  rig.command("quiet_hours", "OFF");
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
  rig.command("volume_day_pct", "40");
  TEST_ASSERT_EQUAL_STRING("40", rig.state("volume").c_str());
  rig.command("volume", "0");
  TEST_ASSERT_EQUAL_STRING("0", rig.state("volume").c_str());
}

void test_commands_from_the_network_are_checked() {
  Rig rig;
  rig.start();
  for (const char* control :
       {"mode", "volume", "eyes", "eyes_brightness", "animation", "infrared", "quiet_hours",
        "motor_from", "volume_day_pct", "speak_hint", "xyz", "", "undocked_idle_factor"}) {
    for (const char* payload : {"", "nan", "-1", "1e9", "{", "\xff\xfe", "null"}) {
      rig.command(control, payload);
    }
  }
  TEST_ASSERT_EQUAL_STRING("normal", rig.state("mode").c_str());
  TEST_ASSERT_EQUAL_STRING("75", rig.state("volume").c_str());
  TEST_ASSERT_EQUAL_STRING("08:00", rig.state("motor_from").c_str());
}

void test_infrared_greeting_is_answered_but_not_our_own_echo() {
  Rig rig;
  rig.start();
  rig.hardware.incoming_ir = *irMessageFromName("hello1");
  rig.run(1500);
  TEST_ASSERT_EQUAL(kIrRepeats, rig.hardware.sent_ir.size());
  TEST_ASSERT_EQUAL_STRING("hello1", rig.read("event/ir_received")["message"].as<const char*>());

  rig.run(60000);
  rig.command("infrared", "party1");
  rig.hardware.incoming_ir = *irMessageFromName("party1");
  rig.run(1500);
  TEST_ASSERT_TRUE(rig.read("event/ir_received")["own"].as<bool>());
  TEST_ASSERT_EQUAL(2 * kIrRepeats, rig.hardware.sent_ir.size());
}

void test_sleeps_in_the_dark_and_wakes_on_touch() {
  Rig rig;
  rig.settings.behaviour.idle_min_s = 3000;
  rig.settings.behaviour.idle_max_s = 3600;
  rig.start();
  rig.hardware.inputs.light = 0.0f;
  rig.run(90000);
  TEST_ASSERT_TRUE(rig.movedTo("sleep"));
  rig.motion.moves.clear();
  rig.press(&Inputs::back, 100);
  rig.run(5000);
  TEST_ASSERT_TRUE(rig.movedTo("home"));
}

void test_mouth_follows_speech_and_stops_with_it() {
  Rig rig;
  rig.start();
  rig.run(100);
  rig.motion.moves.clear();
  rig.motion.move_ms = 40;
  rig.assist.setState(AssistState::kIdle);
  rig.assist.setState(AssistState::kSpeaking);
  rig.playback.beginSpeech({16000, 2, 1});
  std::vector<int16_t> pcm(16000);
  for (size_t i = 0; i < pcm.size(); ++i) {
    pcm[i] = static_cast<int16_t>((i / 3200) % 2 == 0 ? (i % 2 == 0 ? 12000 : -12000) : 0);
  }
  rig.run(50);
  size_t sent = 0;
  for (int i = 0; i < 40; ++i) {
    sent += rig.playback.writeSpeech(reinterpret_cast<const uint8_t*>(pcm.data()) + sent,
                                     pcm.size() * 2 - sent);
    rig.run(50);
  }
  TEST_ASSERT_TRUE(rig.movedTo("mouth_open"));
  TEST_ASSERT_TRUE(rig.movedTo("mouth_closed"));
  rig.assist.setState(AssistState::kIdle);
  rig.run(1000);
  const size_t moves = rig.motion.moves.size();
  rig.run(3000);
  TEST_ASSERT_EQUAL(moves, rig.motion.moves.size());
}

void test_fault_is_reported_once() {
  Rig rig;
  rig.start();
  rig.motion.current.faults = 1;
  rig.motion.current.fault = MotionFault::kStall;
  rig.motion.current.state = MotionState::kFault;
  rig.motion.current.homed = false;
  rig.run(31000);
  TEST_ASSERT_EQUAL(1, rig.events("fault"));
  TEST_ASSERT_EQUAL_STRING("stall", rig.read("event/fault")["kind"].as<const char*>());
  TEST_ASSERT_EQUAL_STRING("OFF", rig.read("diagnostics")["homed"].as<const char*>());
  TEST_ASSERT_EQUAL(1, rig.read("diagnostics")["motor_faults"].as<int>());
}

void test_low_battery_asks_for_its_phrase_only_undocked() {
  Rig rig;
  rig.start();
  rig.hardware.inputs.dock = false;
  rig.hardware.inputs.battery_volts = 1.0f;  // 3.2 V
  rig.run(200000);
  TEST_ASSERT_EQUAL_STRING("LowBattery",
                           rig.read("event/phrase_requested")["phrase"].as<const char*>());
}

void test_nothing_is_written_while_the_motor_runs() {
  Rig rig;
  rig.start();
  const int writes = rig.blobs.writes;
  rig.motion.current.state = MotionState::kMoving;
  rig.motion.remaining = 100000;
  rig.app.setMode(Mode::kEvil, Occasion::kDirect);
  rig.run(1000);
  TEST_ASSERT_EQUAL(writes, rig.blobs.writes);
  rig.motion.current.state = MotionState::kIdle;
  rig.run(100);
  TEST_ASSERT_GREATER_THAN(writes, rig.blobs.writes);
}

void test_works_without_network_and_home_assistant() {
  Rig rig;
  rig.start();
  rig.app.onMqttConnection(false);
  rig.run(100);
  const size_t messages = rig.mqtt.messages.size();
  rig.motion.moves.clear();
  for (int i = 0; i < 3; ++i) {
    rig.press(&Inputs::back, 100);
    rig.run(150);
  }
  rig.run(1500);
  TEST_ASSERT_GREATER_THAN(0, rig.motion.moves.size());
  TEST_ASSERT_EQUAL(messages, rig.mqtt.messages.size());
}

// --- web interface -----------------------------------------------------------------------------

void test_web_settings_are_checked_applied_and_stored() {
  Rig rig;
  rig.start();
  TEST_ASSERT_EQUAL(422, rig.web("POST", "/api/settings", R"({"motion.duty":9999})").status);
  TEST_ASSERT_EQUAL(422, rig.web("POST", "/api/settings", R"({"no.such":1})").status);
  TEST_ASSERT_EQUAL(422, rig.web("POST", "/api/settings", R"({"pins.eyes":18})").status);  // taken
  TEST_ASSERT_FALSE(rig.app.restartNeeded());
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/settings", R"({"motion.duty":140})").status);
  TEST_ASSERT_EQUAL(140, rig.motion.last_config.duty);
  TEST_ASSERT_FALSE(rig.app.restartNeeded());
  rig.web("POST", "/api/settings", R"({"pins.eyes":4})");
  TEST_ASSERT_TRUE(rig.app.restartNeeded());
  rig.web("POST", "/api/settings", R"({"motion.enabled":false})");
  TEST_ASSERT_FALSE(rig.motion.last_config.enabled);  // locking works at once
  rig.run(100);
  TEST_ASSERT_TRUE(rig.blobs.blobs["settings"].find("140") != std::string::npos);
  rig.web("DELETE", "/api/settings");
  rig.run(100);
  TEST_ASSERT_TRUE(rig.blobs.blobs["settings"].find("140") == std::string::npos);
}

void test_releasing_the_motor_takes_a_restart() {
  Rig rig;
  rig.settings.motion.enabled = false;
  rig.start();
  rig.web("POST", "/api/settings", R"({"motion.enabled":true})");
  TEST_ASSERT_FALSE(rig.motion.last_config.enabled);
  TEST_ASSERT_TRUE(rig.app.restartNeeded());
  rig.web("POST", "/api/restart");
  rig.run(100);
  TEST_ASSERT_GREATER_THAN(0, rig.hardware.restarts);
  TEST_ASSERT_TRUE(rig.blobs.blobs["settings"].find("motion.enabled") != std::string::npos);
}

void test_web_calibration() {
  Rig rig;
  rig.start();
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/motion", R"({"jog":-5})").status);
  TEST_ASSERT_EQUAL(-5, rig.motion.jogs.back());
  rig.run(500);
  rig.motion.current.position = 212;
  rig.motion.current.state = MotionState::kIdle;
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/pose", R"({"name":"home"})").status);
  TEST_ASSERT_EQUAL(212, rig.step("home"));
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/pose", R"({"name":"home","step":null})").status);
  TEST_ASSERT_FALSE(rig.app.poses().calibrated("home"));
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/pose", R"({"name":"wink","step":7})").status);
  TEST_ASSERT_EQUAL(400, rig.web("POST", "/api/pose", R"({"name":"Wink!"})").status);
  TEST_ASSERT_EQUAL(400, rig.web("POST", "/api/pose", R"({"name":"wink","step":-1})").status);
  rig.motion.current.homed = false;
  TEST_ASSERT_EQUAL(409, rig.web("POST", "/api/pose", R"({"name":"home"})").status);
  TEST_ASSERT_EQUAL(400, rig.web("POST", "/api/motion", R"({"jog":99999999999})").status);
}

void test_nothing_else_moves_the_shaft_during_calibration() {
  Rig rig;
  rig.start();
  rig.web("POST", "/api/motion", R"({"jog":5})");
  rig.run(500);
  rig.motion.moves.clear();
  rig.press(&Inputs::back, 60);
  rig.run(250000);
  rig.assist.setState(AssistState::kIdle);
  rig.assist.setState(AssistState::kListening);
  rig.run(1000);
  rig.assist.setState(AssistState::kIdle);
  rig.run(1000);
  TEST_ASSERT_EQUAL(0, rig.motion.moves.size());
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/play", R"({"animation":"nod"})").status);
  rig.run(120000);
  rig.motion.moves.clear();
  rig.run(120000);
  TEST_ASSERT_GREATER_THAN(0, rig.motion.moves.size());  // alive again
}

void test_quiet_hours_cover_sound_and_light_of_unprompted_reactions() {
  for (const int hour : {12, 23}) {
    Rig rig;
    rig.hardware.setTime(hour);
    rig.start();
    TEST_ASSERT_EQUAL(200, rig.web("PUT", "/api/reactions", R"([{"on":"ir.any","sound":"x:d=1:a",
        "eyes":"steady"},{"on":"back.press","sound":"x:d=1:a","eyes":"steady"}])")
                               .status);
    const auto active = [&rig] {
      int16_t block[kBlockSamples];
      return rig.playback.render(block, kBlockSamples);
    };
    rig.hardware.incoming_ir = 5;
    rig.run(100);
    TEST_ASSERT_EQUAL(hour == 12, active());
    TEST_ASSERT_EQUAL_FLOAT(hour == 12 ? 1 : 0, rig.hardware.eyes);
    rig.run(10000);
    rig.press(&Inputs::back, 100);  // someone is there
    TEST_ASSERT_TRUE(active());
    TEST_ASSERT_EQUAL_FLOAT(1, rig.hardware.eyes);
  }
}

void test_watching_the_page_does_not_hide_peaks_from_home_assistant() {
  Rig rig;
  rig.settings.behaviour.diagnostics_s = 5;
  rig.start();
  rig.hardware.system.longest_loop_ms = 77;
  rig.web("GET", "/api/status");
  rig.run(6000);
  TEST_ASSERT_EQUAL(77, rig.read("diagnostics")["loop_time"].as<int>());
  TEST_ASSERT_EQUAL(0, rig.hardware.system.longest_loop_ms);
}

void test_web_documents_round_trip() {
  Rig rig;
  rig.start();
  for (const char* path : {"/api/poses", "/api/animations", "/api/reactions"}) {
    const WebReply before = rig.web("GET", path);
    TEST_ASSERT_EQUAL(200, before.status);
    TEST_ASSERT_EQUAL(200, rig.web("PUT", path, before.body.c_str()).status);
    TEST_ASSERT_EQUAL_STRING(before.body.c_str(), rig.web("GET", path).body.c_str());
    TEST_ASSERT_EQUAL(422, rig.web("PUT", path, "5").status);
    TEST_ASSERT_EQUAL(400, rig.web("PUT", path, "{").status);
    TEST_ASSERT_EQUAL(200, rig.web("DELETE", path).status);
  }
  rig.run(2000);
  TEST_ASSERT_EQUAL(1, rig.blobs.blobs.count("reactions"));
}

void test_web_status_and_errors() {
  Rig rig;
  rig.start();
  JsonDocument status;
  deserializeJson(status, rig.web("GET", "/api/status").body);
  TEST_ASSERT_EQUAL_STRING("normal", status["state"]["mode"].as<const char*>());
  TEST_ASSERT_TRUE(status["issues"].is<JsonArray>());
  TEST_ASSERT_FALSE(status["inputs"]["back"].as<bool>());
  TEST_ASSERT_TRUE(status["inputs"]["infrared"].isNull());
  rig.hardware.inputs.back = true;
  rig.run(10);
  rig.hardware.incoming_ir = 5;
  rig.run(10);
  deserializeJson(status, rig.web("GET", "/api/status").body);
  TEST_ASSERT_TRUE(status["inputs"]["back"].as<bool>());
  TEST_ASSERT_EQUAL_STRING(irMessageName(5), status["inputs"]["infrared"].as<const char*>());
  JsonDocument settings;
  deserializeJson(settings, rig.web("GET", "/api/settings").body);
  TEST_ASSERT_EQUAL(settingsFields().size(), settings.size());
  TEST_ASSERT_EQUAL(404, rig.web("GET", "/api/nothing").status);
  TEST_ASSERT_EQUAL(404, rig.web("POST", "/api/nothing").status);
  TEST_ASSERT_EQUAL(405, rig.web("PATCH", "/api/poses").status);
  TEST_ASSERT_EQUAL(409, rig.web("POST", "/api/play", R"({"animation":"moonwalk"})").status);
  TEST_ASSERT_EQUAL(422, rig.web("POST", "/api/sound", R"({"rtttl":"x"})").status);
  TEST_ASSERT_EQUAL(200, rig.web("POST", "/api/sound").status);
  TEST_ASSERT_EQUAL(409, rig.web("POST", "/api/infrared", R"({"message":"moin"})").status);
}

void test_safe_mode_can_restore_defaults() {
  Rig rig;
  rig.blobs.blobs = {{"settings", "{}"}, {"poses", "{}"}};
  const auto request = [&](const char* method, const char* path) {
    return handleSafeModeRequest(rig.store, rig.hardware, method, path).status;
  };
  TEST_ASSERT_EQUAL(200, request("GET", "/api/status"));
  TEST_ASSERT_EQUAL(200, request("DELETE", "/api/settings"));
  TEST_ASSERT_EQUAL(1, rig.blobs.blobs.size());
  TEST_ASSERT_EQUAL(503, request("GET", "/api/settings"));
  TEST_ASSERT_EQUAL(503, request("DELETE", "/api/secrets"));
  TEST_ASSERT_EQUAL(200, request("POST", "/api/restart"));
  TEST_ASSERT_EQUAL(1, rig.hardware.restarts);
}

void test_a_phrase_someone_asked_for_is_heard() {
  Rig rig;
  rig.start();
  rig.hardware.inputs.dock = false;
  rig.run(1000);
  rig.assist.setState(AssistState::kIdle);
  rig.assist.setState(AssistState::kAnnouncing);  // uses up the ration while undocked
  rig.assist.setState(AssistState::kIdle);
  rig.run(100);
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());

  rig.press(&Inputs::tongue, 1000);  // next mode, which is announced
  rig.run(20);
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
  rig.assist.setState(AssistState::kAnnouncing);
  rig.run(20);
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());  // that one only

  rig.assist.setState(AssistState::kIdle);
  rig.command("mode", "normal");
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
  rig.run(20100);
  rig.hardware.setTime(23);
  rig.command("mode", "evil");  // an automation, while everyone sleeps
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());

  rig.app.onMqttConnection(false);
  rig.press(&Inputs::tongue, 1000);  // nobody hears the request, so nothing is awaited
  rig.run(20);
  TEST_ASSERT_FALSE(rig.assist.announcementsAllowed());
}

void test_low_battery_waits_until_it_may_be_heard() {
  Rig rig;
  rig.hardware.setTime(23);
  rig.start();
  rig.hardware.inputs.dock = false;
  rig.hardware.inputs.battery_volts = 1.0f;
  rig.run(200000);
  const int before = rig.events("phrase_requested");
  rig.hardware.setTime(9);
  rig.run(1000);
  TEST_ASSERT_EQUAL(before + 1, rig.events("phrase_requested"));
  TEST_ASSERT_TRUE(rig.assist.announcementsAllowed());
}

void test_an_error_shakes_the_head() {
  Rig rig;
  rig.start();
  rig.assist.setState(AssistState::kIdle);
  rig.assist.setState(AssistState::kThinking);
  rig.run(1000);
  rig.motion.moves.clear();
  rig.assist.report(AssistEvent::Kind::kError, "timeout");
  rig.assist.setState(AssistState::kIdle);
  rig.run(100);
  TEST_ASSERT_EQUAL_STRING("shake", rig.state("animation").c_str());
}

void test_a_lockout_is_not_stored() {
  Rig rig;
  Settings effective = rig.settings;
  effective.motion.enabled = false;
  effective.audio.mic = MicKind::kNone;
  rig.app.begin(rig.settings, effective, rig.now);
  TEST_ASSERT_TRUE(rig.app.restartNeeded());
  JsonDocument change;
  change["quiet.enabled"] = false;
  TEST_ASSERT_FALSE(hasErrors(rig.app.changeSettings(change.as<JsonObjectConst>())));
  TEST_ASSERT_FALSE(rig.motion.last_config.enabled);
  rig.run(100);
  Settings stored;
  rig.store.loadSettings(stored);
  TEST_ASSERT_TRUE(stored.motion.enabled);
  TEST_ASSERT_TRUE(stored.audio.mic == MicKind::kI2s);
}

void test_microphone_gain_changes_while_running() {
  Rig rig;
  rig.start();
  const auto peak = [&] {
    int16_t block[kBlockSamples];
    int highest = 0;
    for (int n = 0; n < 40; ++n) {
      for (size_t i = 0; i < kBlockSamples; ++i) block[i] = i / 8 % 2 == 0 ? 100 : -100;
      rig.capture.feed(block, kBlockSamples);
      highest = *std::max_element(block, block + kBlockSamples);
    }
    return highest;
  };
  JsonDocument change;
  change["audio.mic_gain_db"] = 0;
  rig.app.changeSettings(change.as<JsonObjectConst>());
  const int quiet = peak();
  change["audio.mic_gain_db"] = 20;
  rig.app.changeSettings(change.as<JsonObjectConst>());
  TEST_ASSERT_INT_WITHIN(quiet, quiet * 10, peak());
}

void talkWithOpenMouth(Rig& rig) {
  rig.motion.move_ms = 40;
  rig.assist.setState(AssistState::kIdle);
  rig.assist.setState(AssistState::kSpeaking);
  rig.playback.beginSpeech({16000, 2, 1});
  std::vector<int16_t> loud(16000);
  for (size_t i = 0; i < loud.size(); ++i) loud[i] = i % 2 == 0 ? 12000 : -12000;
  size_t sent = 0;
  for (int i = 0; i < 100 && !rig.movedTo("mouth_open"); ++i) {
    sent += rig.playback.writeSpeech(reinterpret_cast<const uint8_t*>(loud.data()) + sent,
                                     loud.size() * 2 - sent);
    rig.run(10);
  }
  TEST_ASSERT_TRUE(rig.movedTo("mouth_open"));
  rig.run(100);
  rig.motion.moves.clear();
}

void test_an_animation_during_speech_keeps_its_first_pose() {
  Rig rig;
  rig.start();
  talkWithOpenMouth(rig);
  TEST_ASSERT_TRUE(rig.app.play("nod", AnimationPriority::kCommand, Occasion::kDirect));
  rig.run(30);
  TEST_ASSERT_EQUAL(1, rig.motion.moves.size());
  TEST_ASSERT_NOT_EQUAL(rig.step("mouth_closed"), rig.motion.moves.back());
}

void test_calibration_silences_the_mouth_at_once() {
  Rig rig;
  rig.start();
  talkWithOpenMouth(rig);
  rig.web("POST", "/api/motion", R"({"jog":5})");
  rig.run(1000);
  TEST_ASSERT_EQUAL(0, rig.motion.moves.size());
}

void test_a_finished_timer_is_an_event_like_the_others() {
  Rig rig;
  rig.start();
  rig.assist.report(AssistEvent::Kind::kTimerFinished, "");
  rig.run(20);
  TEST_ASSERT_EQUAL_STRING("timer_finished", rig.read("event/assist")["state"].as<const char*>());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_tummy_talks_when_home_assistant_is_there_and_giggles_otherwise);
  RUN_TEST(test_conversation_states_show_in_eyes_and_body);
  RUN_TEST(test_at_night_feedback_is_visual_only);
  RUN_TEST(test_announcements_follow_quiet_hours_and_alarms_do_not);
  RUN_TEST(test_wake_word_only_on_the_dock);
  RUN_TEST(test_evil_mode_lights_the_eyes_persists_and_asks_for_its_phrase);
  RUN_TEST(test_long_tongue_press_changes_the_mode);
  RUN_TEST(test_eyes_can_be_switched_from_home_assistant);
  RUN_TEST(test_schedule_is_configurable_and_survives);
  RUN_TEST(test_commands_from_the_network_are_checked);
  RUN_TEST(test_infrared_greeting_is_answered_but_not_our_own_echo);
  RUN_TEST(test_sleeps_in_the_dark_and_wakes_on_touch);
  RUN_TEST(test_mouth_follows_speech_and_stops_with_it);
  RUN_TEST(test_fault_is_reported_once);
  RUN_TEST(test_low_battery_asks_for_its_phrase_only_undocked);
  RUN_TEST(test_nothing_is_written_while_the_motor_runs);
  RUN_TEST(test_works_without_network_and_home_assistant);
  RUN_TEST(test_web_settings_are_checked_applied_and_stored);
  RUN_TEST(test_releasing_the_motor_takes_a_restart);
  RUN_TEST(test_web_calibration);
  RUN_TEST(test_nothing_else_moves_the_shaft_during_calibration);
  RUN_TEST(test_quiet_hours_cover_sound_and_light_of_unprompted_reactions);
  RUN_TEST(test_watching_the_page_does_not_hide_peaks_from_home_assistant);
  RUN_TEST(test_web_documents_round_trip);
  RUN_TEST(test_web_status_and_errors);
  RUN_TEST(test_safe_mode_can_restore_defaults);
  RUN_TEST(test_a_phrase_someone_asked_for_is_heard);
  RUN_TEST(test_low_battery_waits_until_it_may_be_heard);
  RUN_TEST(test_an_error_shakes_the_head);
  RUN_TEST(test_a_lockout_is_not_stored);
  RUN_TEST(test_microphone_gain_changes_while_running);
  RUN_TEST(test_an_animation_during_speech_keeps_its_first_pose);
  RUN_TEST(test_calibration_silences_the_mouth_at_once);
  RUN_TEST(test_a_finished_timer_is_an_event_like_the_others);
  return UNITY_END();
}
