// The behaviour of the Furby: turns inputs, conversations and commands into movement, light, sound
// and events. Everything it touches is injected, so the whole of it runs in a test.
//
// All methods belong to one task, except where noted. The web interface takes the same lock.
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "furby_app/hardware.h"
#include "furby_assist/assist_types.h"
#include "furby_audio/capture.h"
#include "furby_audio/playback.h"
#include "furby_config/store.h"
#include "furby_core/mailbox.h"
#include "furby_eyes/eyes.h"
#include "furby_link/link.h"
#include "furby_motion/shared_motion.h"
#include "furby_persona/idle.h"
#include "furby_persona/mode.h"
#include "furby_persona/reactions.h"
#include "furby_policy/policy.h"
#include "furby_pose/animations.h"
#include "furby_pose/poses.h"
#include "furby_pose/sequencer.h"
#include "furby_sense/button.h"
#include "furby_sense/light_sensor.h"
#include "furby_sense/power_monitor.h"

namespace furby {

struct AppParts {
  Hardware& hardware;
  MotionPort& motion;
  Playback& playback;
  Capture& capture;
  AssistPort& assist;
  MqttPort& mqtt;
  ConfigStore& store;
};

class App {
 public:
  App(AppParts parts, LinkIdentity identity, uint32_t seed);

  // Loads everything stored next to the settings, which the caller has loaded already. What is in
  // effect differs from what is stored when the caller had to switch something off.
  void begin(const Settings& stored, const Settings& effective, Millis now);
  void begin(const Settings& settings, Millis now) { begin(settings, settings, now); }
  // One round, every 10 ms or so.
  void tick(Millis now);

  // --- from the MQTT client's task --------------------------------------------------------
  void onMqttConnection(bool connected) { mqtt_connected_ = connected; }
  void onMqttMessage(std::string topic, std::string payload) {
    messages_.push({std::move(topic), std::move(payload)});
  }

  // --- for the web interface --------------------------------------------------------------
  // As stored. Pins, drivers and the like take effect with the next restart.
  const Settings& settings() const { return stored_; }
  bool restartNeeded() const { return restart_needed_; }
  const HomeAssistantLink& link() const { return link_; }
  // Validates, applies what can change while running, and stores. Issues marked as errors mean
  // that nothing was changed.
  std::vector<Issue> changeSettings(JsonObjectConst changes);
  PoseTable& poses() { return poses_; }
  AnimationLibrary& animations() { return animations_; }
  ReactionTable& reactions() { return reactions_; }
  // Marks a document for storing; it is written as soon as the motor rests.
  enum class Document : uint8_t { kSettings, kPoses, kAnimations, kReactions, kState };
  void store(Document document);
  void restoreDefaults(Document document);

  MotionPort& motion() { return parts_.motion; }
  // For calibration: stops every animation, and for some minutes only an alarm or the web page
  // itself moves the shaft.
  void holdStill();
  bool play(const std::string& animation, AnimationPriority priority, Occasion occasion);
  bool sendIr(int number);
  void playSound(const std::string& rtttl) { parts_.playback.playJingle(rtttl); }
  void requestRestart() { restart_requested_ = true; }

  Mode mode() const { return mode_; }
  void setMode(Mode mode, Occasion occasion);
  void describeInputs(JsonDocument& out) const;
  void describeState(JsonDocument& out) const;
  void describeHealth(JsonDocument& out);

 private:
  struct Message {
    std::string topic;
    std::string payload;
  };
  struct Hint {  // what Home Assistant says about the announcement that is about to come
    bool alarm = false;
    std::string animation;
    Timer expiry;
  };

  void adoptSettings(const Settings& settings);
  void configureParts();
  void readSenses();
  void onTouch(const char* which, Gesture gesture);
  void onTilt(bool tipped);
  void react(const std::string& trigger, Occasion occasion);
  void handleAssistant();
  void onAssistState(AssistState state);
  void handleMessages();
  bool handleCommand(const std::string& control, const std::string& payload);
  void onSpeakHint(const std::string& payload);
  void handleMotion();
  void handleInfrared();
  void behave();
  void updateEyes();
  void updateLink();
  void saveWhatChanged();

  bool mayMove(Occasion occasion) const;
  bool assistantBusy() const;
  bool canTalk() const;
  void signalError(const std::string& code);
  bool signallingError() const;
  void emit(const char* event, const std::string& type, const JsonDocument& data);
  void requestPhrase(const char* phrase, Occasion occasion);

  AppParts parts_;
  Settings settings_;  // in effect
  Settings stored_;
  bool restart_needed_ = false;
  Millis now_ = 0;
  LocalTime time_;

  Policy policy_;
  Eyes eyes_;
  PoseTable poses_;
  AnimationLibrary animations_;
  Sequencer sequencer_;
  TalkAnimator talk_;
  ReactionTable reactions_;
  IdleBehaviour idle_;
  HomeAssistantLink link_;

  Inputs inputs_;
  Button tummy_;
  Button tongue_;
  Button back_;
  Debouncer tilt_;
  LightSensor light_;
  PowerMonitor power_;

  Mode mode_ = Mode::kNormal;
  bool eyes_switched_ = false;  // by hand, until the mode changes
  bool eyes_on_ = false;
  int eyes_brightness_ = 100;

  AssistState assist_state_ = AssistState::kOffline;
  Occasion voice_occasion_ = Occasion::kDirect;
  bool tummy_talks_ = false;  // the current press started a conversation
  Hint hint_;
  Timer awaited_phrase_;  // someone caused the Furby to ask for a phrase
  bool battery_phrase_due_ = false;
  std::string last_error_;

  Timer calibrating_;
  bool boot_homing_due_ = false;
  bool boot_phrase_due_ = true;
  uint32_t known_faults_ = 0;

  const char* ir_received_ = nullptr;  // name of the last message
  int ir_message_ = -1;
  int ir_repeats_left_ = 0;
  Timer ir_next_;
  Timer ir_deaf_;  // our own transmission echoes in the receiver
  IrDeduplicator ir_filter_;

  std::atomic<bool> mqtt_connected_{false};
  Mailbox<Message, 16> messages_;
  Timer diagnostics_due_;
  Timer state_due_;
  bool unsaved_[5] = {};
  bool restart_requested_ = false;
};

}  // namespace furby
