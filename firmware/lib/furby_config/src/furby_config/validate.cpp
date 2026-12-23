// Cross-field checks for the ESP32 classic (HW-D1).
#include <cstdio>
#include <map>

#include "furby_config/fields.h"

namespace furby {
namespace {

enum Need : unsigned {
  kOutput = 1u << 0,
  kAdc1 = 1u << 1,
  kPullResistor = 1u << 2,
};

struct PinUse {
  const char* key;
  int32_t gpio;
  unsigned needs;
};

bool exists(int32_t gpio) {
  return (gpio >= 0 && gpio <= 5) || (gpio >= 12 && gpio <= 19) || (gpio >= 21 && gpio <= 23) ||
         (gpio >= 25 && gpio <= 27) || (gpio >= 32 && gpio <= 39);
}

bool inputOnly(int32_t gpio) { return gpio >= 34; }

class Checker {
 public:
  void error(const std::string& key, const std::string& message) {
    issues.push_back({true, key, message});
  }
  void warn(const std::string& key, const std::string& message) {
    issues.push_back({false, key, message});
  }

  void pin(const PinUse& use) {
    if (use.gpio == kNoPin) return;
    if (use.gpio >= 6 && use.gpio <= 11) {
      error(use.key, "GPIO 6-11 belong to the flash chip");
      return;
    }
    if (!exists(use.gpio)) {
      error(use.key, "this GPIO does not exist on the module");
      return;
    }
    const auto [other, is_new] = users_.try_emplace(use.gpio, use.key);
    if (!is_new) error(use.key, std::string("already used by ") + other->second);
    if ((use.needs & kOutput) != 0 && inputOnly(use.gpio)) {
      error(use.key, "GPIO 34-39 are input-only");
    }
    if ((use.needs & kAdc1) != 0 && use.gpio < 32) {
      error(use.key, "needs an ADC1 pin (GPIO 32-39); ADC2 stops working with WiFi");
    }
    if ((use.needs & kPullResistor) != 0 && inputOnly(use.gpio)) {
      warn(use.key, "GPIO 34-39 have no internal resistor, fit an external pull-up");
    }
    if (use.gpio == 12 && (use.needs & kOutput) == 0) {
      warn(use.key, "GPIO 12 must be low at power-up, or the module does not start");
    }
    if (use.gpio == 0) warn(use.key, "GPIO 0 is the boot button and selects download mode");
    if (use.gpio == 1 || use.gpio == 3) warn(use.key, "GPIO 1 and 3 carry the serial console");
  }

  void require(const char* key, int32_t gpio, const char* reason) {
    if (gpio == kNoPin) error(key, std::string("required by ") + reason);
  }

  std::vector<Issue> issues;

 private:
  std::map<int32_t, const char*> users_;
};

}  // namespace

std::vector<Issue> validateSettings(const Settings& s) {
  Checker check;
  const Settings::Pins& p = s.pins;
  const PinUse uses[] = {
      {"pins.eyes", p.eyes, kOutput},
      {"pins.motor_pwm", p.motor_pwm, kOutput},
      {"pins.motor_in1", p.motor_in1, kOutput},
      {"pins.motor_in2", p.motor_in2, kOutput},
      {"pins.motor_stby", p.motor_stby, kOutput},
      {"pins.encoder", p.encoder, s.motion.encoder_pull != Pull::kNone ? kPullResistor : 0u},
      {"pins.sync", p.sync, kPullResistor},
      {"pins.ir_rx", p.ir_rx, 0},
      {"pins.ir_tx", p.ir_tx, kOutput},
      {"pins.tummy", p.tummy, kPullResistor},
      {"pins.tongue", p.tongue, kPullResistor},
      {"pins.back", p.back, kPullResistor},
      {"pins.tilt", p.tilt, kPullResistor},
      {"pins.light", p.light, kAdc1},
      {"pins.battery", p.battery, kAdc1},
      {"pins.dock", p.dock, kPullResistor},
      {"pins.i2s_bclk", p.i2s_bclk, kOutput},
      {"pins.i2s_ws", p.i2s_ws, kOutput},
      {"pins.i2s_din", p.i2s_din, 0},
      {"pins.i2s_dout", p.i2s_dout, kOutput},
      {"pins.pdm_clk", p.pdm_clk, kOutput},
      {"pins.pdm_data", p.pdm_data, 0},
      {"pins.mic_adc", p.mic_adc, kAdc1},
      {"pins.dac", p.dac, kOutput},
      {"pins.amp_enable", p.amp_enable, kOutput},
  };
  for (const PinUse& use : uses) check.pin(use);

  if (p.dac != kNoPin && p.dac != 25 && p.dac != 26) {
    check.error("pins.dac", "the internal DAC exists only on GPIO 25 and 26");
  }
  if (s.motion.enabled) {
    check.require("pins.motor_pwm", p.motor_pwm, "motion.enabled");
    check.require("pins.motor_in1", p.motor_in1, "motion.enabled");
    check.require("pins.motor_in2", p.motor_in2, "motion.enabled");
    check.require("pins.encoder", p.encoder, "motion.enabled");
    check.require("pins.sync", p.sync, "motion.enabled");
  }
  if (s.audio.mic == MicKind::kI2s) {
    check.require("pins.i2s_bclk", p.i2s_bclk, "audio.mic = i2s");
    check.require("pins.i2s_ws", p.i2s_ws, "audio.mic = i2s");
    check.require("pins.i2s_din", p.i2s_din, "audio.mic = i2s");
  }
  if (s.audio.mic == MicKind::kPdm) {
    check.require("pins.pdm_clk", p.pdm_clk, "audio.mic = pdm");
    check.require("pins.pdm_data", p.pdm_data, "audio.mic = pdm");
  }
  if (s.audio.mic == MicKind::kAnalog) {
    check.require("pins.mic_adc", p.mic_adc, "audio.mic = analog");
  }
  if (s.audio.speaker == SpeakerKind::kI2s) {
    check.require("pins.i2s_bclk", p.i2s_bclk, "audio.speaker = i2s");
    check.require("pins.i2s_ws", p.i2s_ws, "audio.speaker = i2s");
    check.require("pins.i2s_dout", p.i2s_dout, "audio.speaker = i2s");
  }
  if (s.audio.speaker == SpeakerKind::kDac) {
    check.require("pins.dac", p.dac, "audio.speaker = dac");
  }

  if (s.motion.window_max_ms > s.motion.window_s * 1000) {
    check.error("motion.window_max_ms", "exceeds the window itself, which disables the budget");
  }
  if (s.motion.window_max_undocked_ms > s.motion.window_max_ms) {
    check.warn("motion.window_max_undocked_ms", "has no effect above motion.window_max_ms");
  }
  if (s.motion.tolerance * 4 > s.motion.steps_per_rev) {
    check.error("motion.tolerance", "is too coarse for motion.steps_per_rev");
  }
  if (s.sense.light_bright_pct <= s.sense.light_dark_pct) {
    check.error("sense.light_bright_pct", "must be above sense.light_dark_pct");
  }
  if (s.ir.gap_threshold_us <= s.ir.short_gap_us || s.ir.gap_threshold_us >= s.ir.long_gap_us) {
    check.error("ir.gap_threshold_us", "must lie between the short and the long gap");
  }
  if (s.audio.volume_min_pct > s.audio.volume_max_pct) {
    check.error("audio.volume_min_pct", "must not exceed audio.volume_max_pct");
  }
  if (s.behaviour.idle_min_s > s.behaviour.idle_max_s) {
    check.error("behaviour.idle_min_s", "must not exceed behaviour.idle_max_s");
  }
  return check.issues;
}

bool hasErrors(const std::vector<Issue>& issues) {
  for (const Issue& issue : issues) {
    if (issue.error) return true;
  }
  return false;
}

}  // namespace furby
