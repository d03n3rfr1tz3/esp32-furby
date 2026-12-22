#include "furby_config/fields.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace furby {
namespace {

static_assert(std::is_standard_layout_v<Settings>, "the field table relies on offsetof");

constexpr bool kRestart = true;
constexpr bool kLive = false;

#define AT(member) offsetof(Settings, member)

Field pin(const char* key, size_t offset, const char* help) {
  return {key, FieldType::kPin, offset, -1, 39, nullptr, "GPIO", help, kRestart};
}

Field flag(const char* key, size_t offset, const char* help, bool restart = kLive) {
  return {key, FieldType::kBool, offset, 0, 1, nullptr, "", help, restart};
}

Field integer(const char* key, size_t offset, float min, float max, const char* unit,
              const char* help, bool restart = kLive) {
  return {key, FieldType::kInt, offset, min, max, nullptr, unit, help, restart};
}

Field real(const char* key, size_t offset, float min, float max, const char* unit,
           const char* help) {
  return {key, FieldType::kFloat, offset, min, max, nullptr, unit, help, kLive};
}

Field choice(const char* key, size_t offset, const char* options, const char* help,
             bool restart = kLive) {
  float count = 0;
  for (const char* c = options; *c != '\0'; ++c) count += *c == ',' ? 1 : 0;
  return {key, FieldType::kEnum, offset, 0, count, options, "", help, restart};
}

Field clockTime(const char* key, size_t offset, const char* help) {
  return {key, FieldType::kTimeOfDay, offset, 0, 1439, nullptr, "HH:MM", help, kLive};
}

int32_t intAt(const Settings& settings, size_t offset) {
  int32_t value = 0;
  std::memcpy(&value, reinterpret_cast<const char*>(&settings) + offset, sizeof(value));
  return value;
}

float floatAt(const Settings& settings, size_t offset) {
  float value = 0;
  std::memcpy(&value, reinterpret_cast<const char*>(&settings) + offset, sizeof(value));
  return value;
}

bool boolAt(const Settings& settings, size_t offset) {
  bool value = false;
  std::memcpy(&value, reinterpret_cast<const char*>(&settings) + offset, sizeof(value));
  return value;
}

template <typename T>
void store(Settings& settings, size_t offset, T value) {
  std::memcpy(reinterpret_cast<char*>(&settings) + offset, &value, sizeof(value));
}

std::string optionName(const char* options, int32_t index) {
  const char* start = options;
  while (index-- > 0) start = std::strchr(start, ',') + 1;
  const char* end = std::strchr(start, ',');
  return end != nullptr ? std::string(start, end) : std::string(start);
}

int32_t optionIndex(const Field& field, const char* name) {
  for (int32_t i = 0; i <= static_cast<int32_t>(field.max); ++i) {
    if (optionName(field.options, i) == name) return i;
  }
  return -1;
}

bool sameValue(const Settings& a, const Settings& b, const Field& field) {
  switch (field.type) {
    case FieldType::kBool:
      return boolAt(a, field.offset) == boolAt(b, field.offset);
    case FieldType::kFloat:
      return floatAt(a, field.offset) == floatAt(b, field.offset);
    default:
      return intAt(a, field.offset) == intAt(b, field.offset);
  }
}

std::string rangeMessage(const Field& field) {
  char text[64];
  std::snprintf(text, sizeof(text), "must be between %g and %g", static_cast<double>(field.min),
                static_cast<double>(field.max));
  return text;
}

}  // namespace

const std::vector<Field>& settingsFields() {
  static const std::vector<Field> kFields = {
      pin("pins.eyes", AT(pins.eyes), "Eye LEDs"),
      pin("pins.motor_pwm", AT(pins.motor_pwm), "Motor driver PWMA"),
      pin("pins.motor_in1", AT(pins.motor_in1), "Motor driver AIN1"),
      pin("pins.motor_in2", AT(pins.motor_in2), "Motor driver AIN2"),
      pin("pins.motor_stby", AT(pins.motor_stby), "Motor driver STBY, the hard cut"),
      pin("pins.encoder", AT(pins.encoder), "Optical cam encoder"),
      pin("pins.sync", AT(pins.sync), "Cam sync switch"),
      pin("pins.ir_rx", AT(pins.ir_rx), "Infrared receiver"),
      pin("pins.ir_tx", AT(pins.ir_tx), "Infrared LED"),
      pin("pins.tummy", AT(pins.tummy), "Tummy switch"),
      pin("pins.tongue", AT(pins.tongue), "Tongue switch"),
      pin("pins.back", AT(pins.back), "Back switch"),
      pin("pins.tilt", AT(pins.tilt), "Tilt switch"),
      pin("pins.light", AT(pins.light), "Light sensor (ADC1)"),
      pin("pins.battery", AT(pins.battery), "Battery divider (ADC1)"),
      pin("pins.dock", AT(pins.dock), "Dock / charge signal"),
      pin("pins.i2s_bclk", AT(pins.i2s_bclk), "I2S bit clock, shared by microphone and amplifier"),
      pin("pins.i2s_ws", AT(pins.i2s_ws), "I2S word select, shared by microphone and amplifier"),
      pin("pins.i2s_din", AT(pins.i2s_din), "I2S data from the microphone"),
      pin("pins.i2s_dout", AT(pins.i2s_dout), "I2S data to the amplifier"),
      pin("pins.pdm_clk", AT(pins.pdm_clk), "PDM microphone clock"),
      pin("pins.pdm_data", AT(pins.pdm_data), "PDM microphone data"),
      pin("pins.mic_adc", AT(pins.mic_adc), "Analogue microphone preamplifier (ADC1)"),
      pin("pins.dac", AT(pins.dac), "Internal DAC output, GPIO 25 or 26 only"),
      pin("pins.amp_enable", AT(pins.amp_enable), "Amplifier enable, high while playing"),

      flag("motion.enabled", AT(motion.enabled),
           "Release the motor. Verify the pin map first: docs/commissioning.md", kRestart),
      flag("motion.home_on_boot", AT(motion.home_on_boot), "Find the sync switch after power-up"),
      flag("motion.inverted", AT(motion.inverted), "Swap the motor direction"),
      integer("motion.pwm_hz", AT(motion.pwm_hz), 1000, 40000, "Hz", "Motor PWM frequency",
              kRestart),
      integer("motion.duty", AT(motion.duty), 40, 255, "/255", "Running duty"),
      integer("motion.steps_per_rev", AT(motion.steps_per_rev), 50, 2000, "steps",
              "Encoder edges per camshaft revolution"),
      integer("motion.tolerance", AT(motion.tolerance), 0, 50, "steps",
              "Accepted distance from the commanded angle"),
      choice("motion.stop_mode", AT(motion.stop_mode), "brake,coast", "How to stop at an angle"),
      integer("motion.stop_lead", AT(motion.stop_lead), 0, 100, "steps",
              "Cut the drive this early to absorb the overshoot"),
      integer("motion.settle_ms", AT(motion.settle_ms), 10, 1000, "ms",
              "Standstill needed before a position counts as reached"),
      integer("motion.dead_time_ms", AT(motion.dead_time_ms), 5, 500, "ms",
              "Pause before reversing"),
      integer("motion.stall_ms", AT(motion.stall_ms), 50, 3000, "ms",
              "Driven without an encoder edge for this long means stalled"),
      integer("motion.max_run_ms", AT(motion.max_run_ms), 500, 30000, "ms",
              "Longest continuous run"),
      integer("motion.window_s", AT(motion.window_s), 10, 600, "s", "Duty budget window"),
      integer("motion.window_max_ms", AT(motion.window_max_ms), 1000, 300000, "ms",
              "Motor run time allowed per window"),
      integer("motion.window_max_undocked_ms", AT(motion.window_max_undocked_ms), 500, 300000, "ms",
              "Stricter run time allowed per window while undocked"),
      integer("motion.auto_rehome", AT(motion.auto_rehome), 0, 10, "tries",
              "Homing attempts after a fault before giving up"),
      flag("motion.sync_active_low", AT(motion.sync_active_low), "Sync switch closes to ground",
           kRestart),
      choice("motion.encoder_pull", AT(motion.encoder_pull), "down,up,none",
             "Internal resistor on the encoder pin", kRestart),
      integer("motion.encoder_glitch_us", AT(motion.encoder_glitch_us), 0, 2000, "us",
              "Ignore encoder edges closer together than this", kRestart),

      flag("sense.switches_active_low", AT(sense.switches_active_low),
           "Tummy, back and tongue switches close to ground", kRestart),
      integer("sense.debounce_ms", AT(sense.debounce_ms), 5, 200, "ms", "Switch debounce"),
      integer("sense.long_press_ms", AT(sense.long_press_ms), 300, 5000, "ms", "Long press"),
      integer("sense.multi_gap_ms", AT(sense.multi_gap_ms), 100, 2000, "ms",
              "Longest pause inside a repeated press"),
      integer("sense.stroke_count", AT(sense.stroke_count), 2, 10, "presses",
              "Back presses that make a stroke"),
      integer("sense.stroke_window_ms", AT(sense.stroke_window_ms), 300, 10000, "ms",
              "Window for those presses"),
      flag("sense.tilt_active_low", AT(sense.tilt_active_low), "Tilt switch closes to ground",
           kRestart),
      integer("sense.tilt_debounce_ms", AT(sense.tilt_debounce_ms), 20, 3000, "ms",
              "Tilt switch debounce"),
      flag("sense.light_inverted", AT(sense.light_inverted), "Reading falls when it gets brighter"),
      integer("sense.light_change_pct", AT(sense.light_change_pct), 2, 90, "%",
              "Change within one second that counts as sudden"),
      integer("sense.light_dark_pct", AT(sense.light_dark_pct), 0, 100, "%", "Dark below"),
      integer("sense.light_bright_pct", AT(sense.light_bright_pct), 0, 100, "%", "Bright above"),
      real("sense.battery_ratio", AT(sense.battery_ratio), 1, 20, "x", "Battery divider ratio"),
      real("sense.battery_low_v", AT(sense.battery_low_v), 2.8f, 4.2f, "V", "Low battery below"),
      flag("sense.dock_active_low", AT(sense.dock_active_low), "Dock signal is low when docked",
           kRestart),
      choice("sense.dock_assumed", AT(sense.dock_assumed), "undocked,docked",
             "Dock state to assume while no dock signal is wired"),

      flag("eyes.pwm_usable", AT(eyes.pwm_usable), "PWM dims the eyes smoothly", kRestart),
      integer("eyes.brightness_pct", AT(eyes.brightness_pct), 1, 100, "%", "Normal brightness"),
      integer("eyes.night_pct", AT(eyes.night_pct), 0, 100, "%",
              "Brightness in quiet hours; without PWM the eyes stay off"),

      integer("ir.carrier_hz", AT(ir.carrier_hz), 0, 60000, "Hz", "Transmit carrier, 0 for none",
              kRestart),
      integer("ir.mark_us", AT(ir.mark_us), 50, 1000, "us", "Pulse length"),
      integer("ir.short_gap_us", AT(ir.short_gap_us), 50, 1000, "us", "Short gap"),
      integer("ir.long_gap_us", AT(ir.long_gap_us), 100, 3000, "us", "Long gap"),
      integer("ir.gap_threshold_us", AT(ir.gap_threshold_us), 100, 2000, "us",
              "Received gaps above this are long"),

      choice("audio.mic", AT(audio.mic), "none,i2s,pdm,analog", "Microphone path", kRestart),
      choice("audio.speaker", AT(audio.speaker), "none,i2s,dac", "Speaker path", kRestart),
      flag("audio.mic_right_channel", AT(audio.mic_right_channel),
           "I2S/PDM microphone answers on the right channel", kRestart),
      integer("audio.mic_gain_db", AT(audio.mic_gain_db), 0, 42, "dB", "Microphone gain"),
      integer("audio.highpass_hz", AT(audio.highpass_hz), 20, 1000, "Hz", "Microphone high-pass"),
      integer("audio.volume_min_pct", AT(audio.volume_min_pct), 0, 100, "%", "Quietest volume"),
      integer("audio.volume_max_pct", AT(audio.volume_max_pct), 1, 100, "%", "Loudest volume"),

      integer("voice.port", AT(voice.port), 1024, 65535, "", "Wyoming satellite TCP port",
              kRestart),
      flag("voice.wake_when_docked", AT(voice.wake_when_docked),
           "Stream for wake word detection while docked"),
      integer("voice.listen_timeout_s", AT(voice.listen_timeout_s), 3, 60, "s",
              "Longest utterance"),
      integer("voice.think_timeout_s", AT(voice.think_timeout_s), 5, 120, "s",
              "Longest wait for an answer"),
      integer("voice.handover_ms", AT(voice.handover_ms), 0, 3000, "ms",
              "Pause between ending one pipeline run and starting the next"),

      flag("quiet.enabled", AT(quiet.enabled), "Enforce the schedule"),
      clockTime("quiet.motor_from", AT(quiet.motor_from), "Motor allowed from"),
      clockTime("quiet.motor_to", AT(quiet.motor_to), "Motor allowed until"),
      clockTime("quiet.speech_from", AT(quiet.speech_from), "Unprompted speech allowed from"),
      clockTime("quiet.speech_to", AT(quiet.speech_to), "Unprompted speech allowed until"),
      clockTime("quiet.day_from", AT(quiet.day_from), "Day volume from"),
      clockTime("quiet.day_to", AT(quiet.day_to), "Day volume until"),
      clockTime("quiet.shoulder_from", AT(quiet.shoulder_from), "Shoulder volume from"),
      clockTime("quiet.shoulder_to", AT(quiet.shoulder_to), "Shoulder volume until"),
      integer("quiet.volume_day_pct", AT(quiet.volume_day_pct), 0, 100, "%", "Day volume"),
      integer("quiet.volume_shoulder_pct", AT(quiet.volume_shoulder_pct), 0, 100, "%",
              "Shoulder volume"),
      integer("quiet.volume_night_pct", AT(quiet.volume_night_pct), 0, 100, "%", "Night volume"),
      integer("quiet.volume_alarm_pct", AT(quiet.volume_alarm_pct), 10, 100, "%", "Alarm volume"),
      choice("quiet.unknown_time", AT(quiet.unknown_time), "day,quiet",
             "What to assume until the clock is set"),
      integer("quiet.undocked_speech_gap_s", AT(quiet.undocked_speech_gap_s), 0, 86400, "s",
              "Pause between unprompted phrases while undocked"),
      integer("quiet.undocked_idle_factor", AT(quiet.undocked_idle_factor), 1, 100, "x",
              "Idle movement is this much rarer while undocked"),

      flag("behaviour.idle_enabled", AT(behaviour.idle_enabled), "Blink and shift when idle"),
      integer("behaviour.idle_min_s", AT(behaviour.idle_min_s), 2, 3600, "s",
              "Shortest pause between idle movements"),
      integer("behaviour.idle_max_s", AT(behaviour.idle_max_s), 2, 7200, "s",
              "Longest pause between idle movements"),
      integer("behaviour.sleep_after_dark_s", AT(behaviour.sleep_after_dark_s), 1, 3600, "s",
              "Fall asleep after this long in the dark"),
      integer("behaviour.reaction_gap_ms", AT(behaviour.reaction_gap_ms), 0, 60000, "ms",
              "Pause between any two reactions"),
      flag("behaviour.talk_animation", AT(behaviour.talk_animation),
           "Move the mouth when speaking"),
      integer("behaviour.diagnostics_s", AT(behaviour.diagnostics_s), 5, 3600, "s",
              "Diagnostics publishing interval"),
  };
  return kFields;
}

#undef AT

const Field* findField(const char* key) {
  if (key == nullptr) return nullptr;
  for (const Field& field : settingsFields()) {
    if (std::strcmp(field.key, key) == 0) return &field;
  }
  return nullptr;
}

std::string setField(Settings& settings, const Field& field, JsonVariantConst value) {
  switch (field.type) {
    case FieldType::kBool:
      if (!value.is<bool>()) return "must be true or false";
      store(settings, field.offset, value.as<bool>());
      return {};
    case FieldType::kFloat: {
      if (!value.is<float>()) return "must be a number";
      const float number = value.as<float>();
      if (!std::isfinite(number) || number < field.min || number > field.max) {
        return rangeMessage(field);
      }
      store(settings, field.offset, number);
      return {};
    }
    case FieldType::kEnum: {
      const char* name = value.as<const char*>();
      const int32_t index = name != nullptr ? optionIndex(field, name) : -1;
      if (index < 0) return std::string("must be one of ") + field.options;
      store(settings, field.offset, index);
      return {};
    }
    case FieldType::kTimeOfDay: {
      const char* text = value.as<const char*>();
      const int32_t minute = text != nullptr ? parseTimeOfDay(text) : -1;
      if (minute < 0) return "must be a time as HH:MM";
      store(settings, field.offset, minute);
      return {};
    }
    case FieldType::kInt:
    case FieldType::kPin: {
      if (!value.is<int32_t>()) return "must be a whole number";
      const int32_t number = value.as<int32_t>();
      if (static_cast<float>(number) < field.min || static_cast<float>(number) > field.max) {
        return rangeMessage(field);
      }
      store(settings, field.offset, number);
      return {};
    }
  }
  return "unknown type";
}

void writeField(const Settings& settings, const Field& field, JsonObject object) {
  switch (field.type) {
    case FieldType::kBool:
      object[field.key] = boolAt(settings, field.offset);
      break;
    case FieldType::kFloat:
      object[field.key] = floatAt(settings, field.offset);
      break;
    case FieldType::kEnum:
      object[field.key] = optionName(field.options, intAt(settings, field.offset));
      break;
    case FieldType::kTimeOfDay:
      object[field.key] = formatTimeOfDay(intAt(settings, field.offset));
      break;
    case FieldType::kInt:
    case FieldType::kPin:
      object[field.key] = intAt(settings, field.offset);
      break;
  }
}

void settingsToJson(const Settings& settings, JsonObject object, bool only_changed) {
  static const Settings kDefaults;
  for (const Field& field : settingsFields()) {
    if (only_changed && sameValue(settings, kDefaults, field)) continue;
    writeField(settings, field, object);
  }
}

std::vector<Issue> settingsFromJson(JsonObjectConst object, Settings& settings) {
  std::vector<Issue> issues;
  for (const JsonPairConst entry : object) {
    const Field* field = findField(entry.key().c_str());
    if (field == nullptr) {
      issues.push_back({true, entry.key().c_str(), "unknown setting"});
      continue;
    }
    std::string problem = setField(settings, *field, entry.value());
    if (!problem.empty()) issues.push_back({true, field->key, std::move(problem)});
  }
  return issues;
}

bool applyLiveFields(const Settings& from, Settings& to) {
  bool restart_needed = false;
  for (const Field& field : settingsFields()) {
    if (sameValue(from, to, field)) continue;
    if (field.needs_restart) {
      restart_needed = true;
    } else if (field.type == FieldType::kBool) {
      store(to, field.offset, boolAt(from, field.offset));
    } else if (field.type == FieldType::kFloat) {
      store(to, field.offset, floatAt(from, field.offset));
    } else {
      store(to, field.offset, intAt(from, field.offset));
    }
  }
  return restart_needed;
}

std::string formatTimeOfDay(int32_t minute) {
  char text[16];
  std::snprintf(text, sizeof(text), "%02d:%02d", static_cast<int>(minute / 60),
                static_cast<int>(minute % 60));
  return text;
}

int32_t parseTimeOfDay(const char* text) {
  if (std::strlen(text) != 5 || text[2] != ':') return -1;
  for (const int i : {0, 1, 3, 4}) {
    if (text[i] < '0' || text[i] > '9') return -1;
  }
  const int32_t hour = (text[0] - '0') * 10 + (text[1] - '0');
  const int32_t minute = (text[3] - '0') * 10 + (text[4] - '0');
  return hour < 24 && minute < 60 ? hour * 60 + minute : -1;
}

}  // namespace furby
