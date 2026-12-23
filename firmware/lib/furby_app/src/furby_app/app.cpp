#include "furby_app/app.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "furby_audio/tone.h"
#include "furby_core/log.h"

namespace furby {
namespace {

constexpr const char* kTag = "app";
constexpr Millis kHintLifeMs = 20000;  // rendering a long phrase takes its time
constexpr const char* kErrorAnimation = "shake";
constexpr Millis kErrorSignalMs = 2500;
constexpr Millis kTimerSignalMs = 6000;
constexpr Millis kFlickerMs = 480;
constexpr Millis kStateIntervalMs = 200;
constexpr Millis kCalibrationMs = 5 * 60 * 1000;  // long enough to look at a pose from all sides
constexpr const char* kDocuments[] = {"settings", "poses", "animations", "reactions", "state"};

const char* onOff(bool on) { return on ? "ON" : "OFF"; }

// Commands arrive as plain text from the network.
std::optional<int> parsePercent(const std::string& text) {
  char* end = nullptr;
  const float value = std::strtof(text.c_str(), &end);
  const bool in_range = value >= 0 && value <= 100;  // false for "nan" as well
  if (end == text.c_str() || *end != '\0' || !in_range) return std::nullopt;
  return static_cast<int>(std::lround(value));
}

std::optional<bool> parseSwitch(const std::string& text) {
  if (text == "ON") return true;
  if (text == "OFF") return false;
  return std::nullopt;
}

ButtonTiming timingOf(const Settings::Sense& sense, bool strokes) {
  ButtonTiming timing;
  timing.debounce = static_cast<Millis>(sense.debounce_ms);
  timing.long_press = static_cast<Millis>(sense.long_press_ms);
  timing.multi_gap = static_cast<Millis>(sense.multi_gap_ms);
  timing.stroke_count = strokes ? sense.stroke_count : 0;
  timing.stroke_window = static_cast<Millis>(sense.stroke_window_ms);
  return timing;
}

}  // namespace

App::App(AppParts parts, LinkIdentity identity, uint32_t seed)
    : parts_(parts),
      sequencer_(parts.motion, poses_, animations_),
      talk_(parts.motion, poses_),
      idle_(seed),
      link_(parts.mqtt, std::move(identity)) {}

void App::begin(const Settings& stored, const Settings& effective, Millis now) {
  stored_ = stored;
  settings_ = effective;
  restart_needed_ = applyLiveFields(stored_, settings_);
  now_ = now;
  configureParts();

  JsonDocument document;
  const auto report = [](const char* name, const std::string& problem) {
    if (!problem.empty()) FURBY_LOGE(kTag, "stored %s ignored: %s", name, problem.c_str());
  };
  if (parts_.store.load("poses", document)) {
    report("poses", poses_.fromJson(document.as<JsonObjectConst>()));
  }
  if (parts_.store.load("animations", document)) {
    report("animations", animations_.fromJson(document.as<JsonObjectConst>()));
  }
  if (parts_.store.load("reactions", document)) {
    report("reactions", reactions_.fromJson(document.as<JsonArrayConst>()));
  }
  if (parts_.store.load("state", document)) {
    mode_ = modeFromString(document["mode"]).value_or(Mode::kNormal);
  }
  boot_homing_due_ = settings_.motion.enabled && settings_.motion.home_on_boot;
  known_faults_ = parts_.motion.status().faults;
  FURBY_LOGI(kTag, "mode %s", toString(mode_));
}

void App::configureParts() {
  policy_.configure(settings_);
  eyes_.configure(settings_.eyes.pwm_usable);
  tummy_.configure(timingOf(settings_.sense, false));
  tongue_.configure(timingOf(settings_.sense, false));
  back_.configure(timingOf(settings_.sense, true));
  light_.configure(settings_.sense);
  power_.configure(settings_.sense, settings_.pins.dock != kNoPin);
  idle_.configure(settings_.behaviour);
  reactions_.setMinimumGap(static_cast<Millis>(settings_.behaviour.reaction_gap_ms));
  parts_.capture.configure(settings_.audio.highpass_hz, settings_.audio.mic_gain_db);
}

void App::tick(Millis now) {
  now_ = now;
  time_ = parts_.hardware.localTime();
  readSenses();
  policy_.update(now, time_, power_.docked());
  handleMessages();
  handleAssistant();
  handleInfrared();
  handleMotion();
  behave();
  updateEyes();
  updateLink();
  saveWhatChanged();
}

// --- senses ------------------------------------------------------------------------------------

void App::readSenses() {
  inputs_ = parts_.hardware.readInputs();
  if (power_.updateDock(now_, inputs_.dock)) {
    JsonDocument data;
    data["docked"] = power_.docked();
    emit("dock_changed", power_.docked() ? "docked" : "undocked", data);
  }
  parts_.motion.setDocked(power_.docked());
  if (settings_.pins.battery != kNoPin && power_.updateBattery(now_, inputs_.battery_volts) &&
      !power_.docked()) {
    battery_phrase_due_ = true;
  }
  if (power_.docked() || !power_.batteryLow()) battery_phrase_due_ = false;
  // Said once, so it waits until it may be heard.
  if (battery_phrase_due_ && link_.announced() && policy_.speechHours()) {
    battery_phrase_due_ = false;
    requestPhrase("LowBattery", Occasion::kDirect);
  }

  onTouch("tummy", tummy_.update(now_, inputs_.tummy));
  onTouch("tongue", tongue_.update(now_, inputs_.tongue));
  onTouch("back", back_.update(now_, inputs_.back));
  if (settings_.pins.tilt != kNoPin &&
      tilt_.update(now_, inputs_.tilted, static_cast<Millis>(settings_.sense.tilt_debounce_ms))) {
    onTilt(tilt_.state());
  }

  if (settings_.pins.light == kNoPin) return;
  const LightEvent change = light_.update(now_, inputs_.light);
  if (change == LightEvent::kNone) return;
  const char* direction = change == LightEvent::kBrighter ? "brighter" : "darker";
  JsonDocument data;
  data["direction"] = direction;
  data["level"] = static_cast<int>(light_.level() * 100);
  emit("light_changed", direction, data);
  react(std::string("light.") + direction, Occasion::kUnprompted);
}

void App::onTouch(const char* which, Gesture gesture) {
  if (gesture == Gesture::kNone) return;
  const char* kind = toString(gesture);
  const bool is_tummy = std::strcmp(which, "tummy") == 0;
  JsonDocument data;
  data["which"] = which;
  data["kind"] = kind;
  if (gesture == Gesture::kMultiPress || gesture == Gesture::kStroke) {
    data["count"] = is_tummy ? tummy_.count()
                             : (std::strcmp(which, "back") == 0 ? back_.count() : tongue_.count());
  }
  emit("touched", std::string(which) + "_" + kind, data);
  idle_.disturb(now_);

  if (is_tummy) {
    // A press on the tummy is push-to-talk whenever there is someone to talk to. The gestures
    // that the same press turns into later then mean nothing further.
    if (gesture == Gesture::kPress) {
      tummy_talks_ = canTalk();
      if (tummy_talks_) parts_.assist.pressToTalk();
    }
    if (tummy_talks_) return;
  }
  react(std::string(which) + "." + kind, Occasion::kDirect);
}

void App::onTilt(bool tipped) {
  const char* kind = tipped ? "tipped" : "upright";
  JsonDocument data;
  data["which"] = "tilt";
  data["kind"] = kind;
  emit("touched", std::string("tilt_") + kind, data);
  idle_.disturb(now_);
  react(std::string("tilt.") + kind, Occasion::kDirect);
}

void App::react(const std::string& trigger, Occasion occasion) {
  if (assistantBusy()) return;  // a conversation is worth more than a wiggle
  const Reaction* match = reactions_.match(trigger, mode_, now_);
  if (match == nullptr) return;
  const Reaction reaction = *match;
  if (!reaction.animation.empty()) {
    play(reaction.animation, AnimationPriority::kReaction, occasion);
  }
  // Nobody may be there to see or hear it, so the quiet hours apply to all of it.
  const Verdict verdict = policy_.decide(occasion);
  if (reaction.eyes.has_value() && verdict.eyes > 0) {
    eyes_.setFor(EyeLayer::kReaction, *reaction.eyes, now_, reaction.eyes_ms);
  }
  if (!reaction.sound.empty() && verdict.speech) playSound(reaction.sound);
  if (!reaction.phrase.empty()) requestPhrase(reaction.phrase.c_str(), occasion);
  if (reaction.ir >= 0) sendIr(reaction.ir);
  if (reaction.set_mode == "next") {
    setMode(nextMode(mode_), occasion);
  } else if (!reaction.set_mode.empty()) {
    setMode(modeFromString(reaction.set_mode.c_str()).value_or(mode_), occasion);
  }
}

// --- conversations -----------------------------------------------------------------------------

bool App::canTalk() const {
  return assist_state_ != AssistState::kOffline && settings_.audio.mic != MicKind::kNone;
}

bool App::assistantBusy() const {
  return assist_state_ != AssistState::kOffline && assist_state_ != AssistState::kIdle;
}

void App::handleAssistant() {
  parts_.assist.setWakeWordWanted(power_.docked() && settings_.voice.wake_when_docked &&
                                  settings_.audio.mic != MicKind::kNone);
  if (hint_.expiry.fire(now_)) hint_ = {};
  if (awaited_phrase_.expired(now_)) awaited_phrase_.cancel();
  parts_.assist.setAnnouncementsAllowed(hint_.alarm || awaited_phrase_.armed() ||
                                        policy_.decide(Occasion::kUnprompted).speech);

  while (const auto event = parts_.assist.nextEvent()) {
    switch (event->kind) {
      case AssistEvent::Kind::kState:
        onAssistState(event->state);
        break;
      case AssistEvent::Kind::kError:
        signalError(event->text);
        break;
      case AssistEvent::Kind::kTimerFinished: {
        JsonDocument data;
        data["state"] = "timer_finished";
        emit("assist", "timer_finished", data);
        idle_.disturb(now_);
        voice_occasion_ = Occasion::kDirect;  // someone asked for it
        playSound(jingles::kTimer);
        eyes_.setFor(EyeLayer::kReaction, EyePattern::kFastBlink, now_, kTimerSignalMs);
        break;
      }
    }
  }
}

void App::onAssistState(AssistState state) {
  const AssistState before = assist_state_;
  assist_state_ = state;
  JsonDocument data;
  data["state"] = toString(state);
  emit("assist", toString(state), data);

  const EyeTable& table = eyeTable(mode_);
  if (assistantBusy()) {
    idle_.disturb(now_);
    eyes_.set(EyeLayer::kAssistant, eyePatternFor(table, state));
  } else {
    eyes_.clear(EyeLayer::kAssistant);
  }

  voice_occasion_ = Occasion::kDirect;
  switch (state) {
    case AssistState::kListening:
      if (table.flicker_on_listening) {
        eyes_.setFor(EyeLayer::kReaction, EyePattern::kFastBlink, now_, kFlickerMs);
      } else {
        eyes_.clear(EyeLayer::kReaction);
      }
      play("listen", AnimationPriority::kAssistant, Occasion::kDirect);
      break;
    case AssistState::kThinking:
      play("think", AnimationPriority::kAssistant, Occasion::kDirect);
      break;
    case AssistState::kSpeaking:
      sequencer_.stop();
      break;
    case AssistState::kAnnouncing: {
      voice_occasion_ = hint_.alarm               ? Occasion::kAlarm
                        : awaited_phrase_.armed() ? Occasion::kDirect
                                                  : Occasion::kUnprompted;
      if (voice_occasion_ == Occasion::kUnprompted) policy_.unpromptedSpeechStarted();
      if (!hint_.alarm) awaited_phrase_.cancel();
      if (!hint_.animation.empty()) {
        play(hint_.animation, AnimationPriority::kCommand, voice_occasion_);
      }
      hint_ = {};
      break;
    }
    case AssistState::kIdle:
      if (before != AssistState::kOffline && !signallingError()) {
        play("rest", AnimationPriority::kAssistant, Occasion::kDirect);
      }
      break;
    case AssistState::kOffline:
      break;
  }
}

bool App::signallingError() const {
  return sequencer_.playing() && sequencer_.current() == kErrorAnimation;
}

void App::signalError(const std::string& code) {
  last_error_ = code;
  JsonDocument data;
  data["state"] = "error";
  data["code"] = code;
  emit("assist", "error", data);
  eyes_.setFor(EyeLayer::kReaction, eyeTable(mode_).error, now_, kErrorSignalMs);
  voice_occasion_ = Occasion::kDirect;
  playSound(jingles::kError);
  play(kErrorAnimation, AnimationPriority::kAssistant, Occasion::kDirect);
}

// --- infrared ----------------------------------------------------------------------------------

bool App::sendIr(int number) {
  if (settings_.pins.ir_tx == kNoPin || number < 0 || number >= kIrMessages) return false;
  ir_message_ = number;
  ir_repeats_left_ = kIrRepeats;
  ir_next_.arm(now_, 0);
  return true;
}

void App::handleInfrared() {
  if (ir_repeats_left_ > 0 && ir_next_.fire(now_)) {
    parts_.hardware.sendIr(encodeIr(ir_message_, settings_.ir));
    --ir_repeats_left_;
    ir_next_.arm(now_, kIrRepeatPauseMs);
    ir_deaf_.arm(now_, 3 * kIrRepeatPauseMs);
  }
  if (ir_deaf_.expired(now_)) ir_deaf_.cancel();

  const std::optional<int> received = parts_.hardware.receiveIr();
  if (!received.has_value() || !ir_filter_.isNew(*received, now_)) return;
  // Hearing ourselves is reported, which makes a loopback test possible, but never answered.
  const bool own = ir_deaf_.armed();
  const char* name = irMessageName(*received);
  JsonDocument data;
  ir_received_ = name;
  data["message"] = name;
  data["number"] = *received;
  data["own"] = own;
  emit("ir_received", name, data);
  if (own) return;
  idle_.disturb(now_);
  react(std::string("ir.") + name, Occasion::kUnprompted);
}

// --- movement ----------------------------------------------------------------------------------

bool App::play(const std::string& animation, AnimationPriority priority, Occasion occasion) {
  return mayMove(occasion) && sequencer_.play(animation, priority);
}

bool App::mayMove(Occasion occasion) const {
  if (calibrating_.armed() && occasion != Occasion::kAlarm) return false;
  return policy_.decide(occasion).motor;
}

void App::holdStill() {
  sequencer_.stop();
  talk_.yield();
  idle_.disturb(now_);
  calibrating_.arm(now_, kCalibrationMs);
}

void App::handleMotion() {
  if (calibrating_.expired(now_)) calibrating_.cancel();
  const MotionStatus status = parts_.motion.status();
  if (status.faults != known_faults_) {
    known_faults_ = status.faults;
    JsonDocument data;
    data["kind"] = toString(status.fault);
    data["count"] = status.faults;
    emit("fault", toString(status.fault), data);
  }
  // Homing makes noise, so at night it waits for the morning.
  if (boot_homing_due_ && status.state == MotionState::kIdle && mayMove(Occasion::kUnprompted)) {
    boot_homing_due_ = !parts_.motion.home();
  }
}

void App::behave() {
  const MotionStatus status = parts_.motion.status();
  IdleBehaviour::Situation situation;
  situation.may_move = mayMove(Occasion::kUnprompted) && !assistantBusy() &&
                       !sequencer_.playing() && status.homed && status.state == MotionState::kIdle;
  situation.dark_for = settings_.pins.light != kNoPin ? light_.darkFor(now_) : 0;
  situation.slowdown = policy_.idleFactor();
  situation.load = status.load;
  if (const char* animation = idle_.tick(now_, situation)) {
    play(animation, AnimationPriority::kIdle, Occasion::kUnprompted);
  }
  sequencer_.tick(now_);

  const bool speaking =
      assist_state_ == AssistState::kSpeaking || assist_state_ == AssistState::kAnnouncing;
  const Verdict verdict = policy_.decide(voice_occasion_);
  if (sequencer_.playing()) {
    talk_.yield();
  } else {
    talk_.tick(now_, speaking && settings_.behaviour.talk_animation && mayMove(voice_occasion_),
               parts_.playback.loudness());
  }
  parts_.playback.setVolume(verdict.volume_pct);
}

// --- eyes --------------------------------------------------------------------------------------

void App::updateEyes() {
  EyePattern rest = idle_.asleep() ? EyePattern::kOff : eyeTable(mode_).rest;
  if (eyes_switched_) rest = eyes_on_ ? EyePattern::kSteady : EyePattern::kOff;
  eyes_.set(EyeLayer::kRest, rest);

  // Whatever answers a person may be seen at night; what merely glows may not.
  const bool resting = eyes_.activeLayer() == EyeLayer::kRest;
  const bool asked_for = !resting || (eyes_switched_ && eyes_on_);
  float ceiling = policy_.decide(asked_for ? Occasion::kDirect : Occasion::kUnprompted).eyes;
  if (resting && eyes_switched_) ceiling *= static_cast<float>(eyes_brightness_) / 100.0f;
  if (!settings_.eyes.pwm_usable && ceiling > 0) ceiling = 1;
  parts_.hardware.setEyes(eyes_.level(now_, ceiling));
}

void App::setMode(Mode mode, Occasion occasion) {
  if (mode == mode_) return;
  JsonDocument data;
  data["from"] = toString(mode_);
  data["to"] = toString(mode);
  mode_ = mode;
  eyes_switched_ = false;
  store(Document::kState);
  FURBY_LOGI(kTag, "mode %s", toString(mode));
  emit("mode_changed", toString(mode), data);
  requestPhrase("Mode", occasion);
}

// --- Home Assistant ----------------------------------------------------------------------------

void App::emit(const char* event, const std::string& type, const JsonDocument& data) {
  link_.event(event, type, data, time_.epoch);
}

void App::requestPhrase(const char* phrase, Occasion occasion) {
  // What comes back is an announcement like any other. Asked for by a person, it is an answer.
  if (occasion == Occasion::kDirect && link_.online()) awaited_phrase_.arm(now_, kHintLifeMs);
  JsonDocument data;
  data["phrase"] = phrase;
  data["mode"] = toString(mode_);
  emit("phrase_requested", "requested", data);
}

void App::handleMessages() {
  while (const auto message = messages_.pop()) {
    const std::optional<std::string> control = link_.commandOf(message->topic);
    if (!control.has_value()) continue;
    if (!handleCommand(*control, message->payload)) {
      FURBY_LOGW(kTag, "command %.32s refused", control->c_str());
    }
  }
}

bool App::handleCommand(const std::string& control, const std::string& payload) {
  if (control == "mode") {
    const auto mode = modeFromString(payload.c_str());
    // An automation may do this at night, when nobody wants to hear about it.
    const bool audible = policy_.speechHours();
    if (mode.has_value()) setMode(*mode, audible ? Occasion::kDirect : Occasion::kUnprompted);
    return mode.has_value();
  }
  if (control == "volume") {
    const auto percent = parsePercent(payload);
    if (percent.has_value()) policy_.setVolume(*percent);
    return percent.has_value();
  }
  if (control == "eyes") {
    const auto on = parseSwitch(payload);
    if (!on.has_value()) return false;
    eyes_switched_ = true;
    eyes_on_ = *on;
    return true;
  }
  if (control == "eyes_brightness") {
    const auto percent = parsePercent(payload);
    if (!percent.has_value()) return false;
    eyes_switched_ = true;
    eyes_on_ = *percent > 0;
    if (*percent > 0) eyes_brightness_ = *percent;
    return true;
  }
  if (control == "animation") {
    if (payload == HomeAssistantLink::kNothing) {
      sequencer_.stop();
      return true;
    }
    return play(payload, AnimationPriority::kCommand, Occasion::kUnprompted);
  }
  if (control == "infrared") {
    return payload == HomeAssistantLink::kNothing ||
           sendIr(irMessageFromName(payload.c_str()).value_or(-1));
  }
  if (control == "home") {
    sequencer_.stop();
    return parts_.motion.home();
  }
  if (control == "restart") {
    requestRestart();
    return true;
  }
  if (control == "speak_hint") {
    onSpeakHint(payload);
    return true;
  }
  if (control == "voice_changed") {
    // Home Assistant ends the wake word run of the old pipeline without a word.
    parts_.assist.renewWakeWord();
    return true;
  }

  // Everything else is a member of the schedule under its own name.
  const Field* field =
      findField(control == "quiet_hours" ? "quiet.enabled" : ("quiet." + control).c_str());
  if (field == nullptr) return false;
  JsonDocument changes;
  if (field->type == FieldType::kBool) {
    const auto on = parseSwitch(payload);
    if (!on.has_value()) return false;
    changes[field->key] = *on;
  } else if (field->type == FieldType::kTimeOfDay) {
    changes[field->key] = payload;
  } else {
    const auto percent = parsePercent(payload);
    if (!percent.has_value()) return false;
    changes[field->key] = *percent;
  }
  return !hasErrors(changeSettings(changes.as<JsonObjectConst>()));
}

void App::onSpeakHint(const std::string& payload) {
  JsonDocument document;
  if (deserializeJson(document, payload) != DeserializationError::Ok) return;
  const bool alarm = document["priority"] == "alarm";
  if (hint_.alarm && !alarm) return;  // the alarm is still on its way and must not lose its rank
  hint_.alarm = alarm;
  hint_.animation = document["animation"] | "";
  hint_.expiry.arm(now_, kHintLifeMs);
  // Home Assistant refuses a second announcement until the first has been played.
  if (hint_.alarm) parts_.assist.interrupt();
}

// Raw levels, for checking wiring and polarity.
void App::describeInputs(JsonDocument& out) const {
  const auto level = [&out](const char* name, int32_t pin, bool active) {
    if (pin == kNoPin) {
      out[name] = nullptr;
    } else {
      out[name] = active;
    }
  };
  const Settings::Pins& pins = settings_.pins;
  level("tummy", pins.tummy, inputs_.tummy);
  level("tongue", pins.tongue, inputs_.tongue);
  level("back", pins.back, inputs_.back);
  level("tilt", pins.tilt, inputs_.tilted);
  level("dock", pins.dock, inputs_.dock);
  out["infrared"] = ir_received_;
}

void App::describeState(JsonDocument& out) const {
  out["mode"] = toString(mode_);
  out["volume"] = policy_.volume();
  const bool lit = eyes_switched_ ? eyes_on_ : eyeTable(mode_).rest != EyePattern::kOff;
  out["eyes"] = onOff(lit);
  out["eyes_brightness"] = eyes_brightness_;
  out["quiet_hours"] = onOff(settings_.quiet.enabled);
  out["animation"] =
      sequencer_.playing() ? sequencer_.current().c_str() : HomeAssistantLink::kNothing;
  out["infrared"] = ir_repeats_left_ > 0 ? irMessageName(ir_message_) : HomeAssistantLink::kNothing;
  out["docked"] = onOff(power_.docked());
  out["assistant"] = toString(assist_state_);
  for (const Field& field : settingsFields()) {
    if (std::strncmp(field.key, "quiet.", 6) != 0 || field.type == FieldType::kBool) continue;
    if (field.type != FieldType::kTimeOfDay && std::strncmp(field.key + 6, "volume_", 7) != 0) {
      continue;
    }
    JsonDocument value;
    writeField(stored_, field, value.to<JsonObject>());
    out[field.key + 6] = value[field.key];
  }
}

void App::describeHealth(JsonDocument& out) {
  const SystemInfo system = parts_.hardware.systemInfo();
  const MotionStatus motion = parts_.motion.status();
  if (settings_.pins.battery != kNoPin) {
    out["battery_voltage"] = serialized(std::to_string(power_.batteryVolts()).substr(0, 4));
  } else {
    out["battery_voltage"] = nullptr;
  }
  out["battery_low"] = onOff(power_.batteryLow());
  out["uptime"] = system.uptime_s;
  out["wifi_signal"] = system.wifi_dbm;
  out["wifi_reconnects"] = system.wifi_reconnects;
  out["free_heap"] = system.free_heap;
  out["min_free_heap"] = system.min_free_heap;
  out["min_free_stack"] = system.min_free_stack;
  out["reset_reason"] = system.reset_reason;
  out["loop_time"] = system.longest_loop_ms;
  out["audio_time"] = system.longest_audio_us;
  out["light_level"] = static_cast<int>(light_.level() * 100);
  if (motion.homed) {
    out["cam_position"] = motion.position;
  } else {
    out["cam_position"] = nullptr;
  }
  out["homed"] = onOff(motion.homed);
  out["measured_steps"] = motion.measured_steps;
  out["position_error"] = motion.last_error;
  out["motor_state"] = toString(motion.state);
  out["motor_fault"] = toString(motion.fault);
  out["motor_faults"] = motion.faults;
  out["motor_stalls"] = motion.stalls;
  out["motor_resyncs"] = motion.resyncs;
  out["motor_load"] = static_cast<int>(motion.load * 100);
  out["microphone_level"] = static_cast<int>(parts_.capture.levelDb());
  out["microphone_works"] = system.microphone_works;
  out["speaker_works"] = system.speaker_works;
  out["wake_word_active"] = parts_.assist.wakeWordActive();
  out["assistant_error"] = last_error_.empty() ? "none" : last_error_.c_str();
  out["audio_dropouts"] = parts_.playback.underruns() + parts_.capture.overruns();
}

void App::updateLink() {
  if (mqtt_connected_ != link_.online()) {
    if (link_.online()) {
      link_.disconnected();
    } else {
      LinkFeatures features;
      features.dimmable_eyes = settings_.eyes.pwm_usable;
      for (const Animation& animation : animations_.all()) {
        features.animations.push_back(animation.name);
      }
      link_.connected(std::move(features));
      diagnostics_due_.arm(now_, 0);
    }
  }
  if (!link_.online()) return;
  link_.tick();
  if (!link_.announced()) return;
  if (boot_phrase_due_) {
    boot_phrase_due_ = false;
    requestPhrase("Boot", Occasion::kUnprompted);
  }
  if (state_due_.armed() && !state_due_.expired(now_)) return;
  state_due_.arm(now_, kStateIntervalMs);
  JsonDocument state;
  describeState(state);
  link_.setState(state);
  if (diagnostics_due_.fire(now_)) {
    diagnostics_due_.arm(now_, static_cast<Millis>(settings_.behaviour.diagnostics_s) * 1000);
    JsonDocument health;
    describeHealth(health);
    link_.setDiagnostics(health);
    parts_.hardware.resetPeaks();
  }
}

// --- configuration -----------------------------------------------------------------------------

std::vector<Issue> App::changeSettings(JsonObjectConst changes) {
  Settings candidate = stored_;
  std::vector<Issue> issues;
  for (const JsonPairConst change : changes) {
    const Field* field = findField(change.key().c_str());
    const std::string problem =
        field == nullptr ? "unknown setting" : setField(candidate, *field, change.value());
    if (!problem.empty()) issues.push_back({true, change.key().c_str(), problem});
  }
  if (hasErrors(issues)) return issues;
  issues = validateSettings(candidate);
  if (!hasErrors(issues)) adoptSettings(candidate);
  return issues;
}

void App::adoptSettings(const Settings& settings) {
  stored_ = settings;
  store(Document::kSettings);
  restart_needed_ = applyLiveFields(stored_, settings_);
  configureParts();
  // Releasing the motor takes a restart, locking it does not.
  Settings::Motion motion = settings_.motion;
  motion.enabled = motion.enabled && stored_.motion.enabled;
  parts_.motion.configure(motion);
}

void App::store(Document document) {
  unsaved_[static_cast<int>(document)] = true;
  // The list of animations is part of what Home Assistant has been told.
  if (document == Document::kAnimations) link_.disconnected();
}

void App::restoreDefaults(Document document) {
  switch (document) {
    case Document::kSettings:
      adoptSettings({});
      break;
    case Document::kPoses:
      poses_ = PoseTable();
      break;
    case Document::kAnimations:
      animations_ = AnimationLibrary();
      break;
    case Document::kReactions:
      reactions_ = ReactionTable();
      reactions_.setMinimumGap(static_cast<Millis>(settings_.behaviour.reaction_gap_ms));
      break;
    case Document::kState:
      break;
  }
  store(document);
}

// Writing to flash halts both processor cores for some milliseconds, encoder counting included.
// So it waits until the shaft stands still.
void App::saveWhatChanged() {
  const MotionState motion = parts_.motion.status().state;
  if (motion == MotionState::kMoving || motion == MotionState::kHoming) return;
  for (int i = 0; i < 5; ++i) {
    if (!unsaved_[i]) continue;
    unsaved_[i] = false;
    bool saved = false;
    JsonDocument document;
    switch (static_cast<Document>(i)) {
      case Document::kSettings:
        saved = parts_.store.saveSettings(stored_);
        break;
      case Document::kPoses:
        poses_.toJson(document.to<JsonObject>());
        saved = parts_.store.save(kDocuments[i], document);
        break;
      case Document::kAnimations:
        animations_.toJson(document.to<JsonObject>());
        saved = parts_.store.save(kDocuments[i], document);
        break;
      case Document::kReactions:
        reactions_.toJson(document.to<JsonArray>());
        saved = parts_.store.save(kDocuments[i], document);
        break;
      case Document::kState:
        document["mode"] = toString(mode_);
        saved = parts_.store.save(kDocuments[i], document);
        break;
    }
    if (!saved) FURBY_LOGE(kTag, "could not store %s", kDocuments[i]);
    return;  // one per round
  }
  if (restart_requested_) parts_.hardware.restart();
}

}  // namespace furby
