// Everything about this Furby that can be tuned without recompiling.
//
// Credentials are *not* here: they live in the ignored `config.h` (NFR-8). A value that only the
// bench can supply is a setting with a cautious default; a signal that is not wired is a pin set
// to `kNoPin`, which switches the feature behind it off.
//
// The defaults below are the single source of truth. `fields.cpp` describes each member (key,
// bounds, help text) for persistence, validation and the web interface.
#pragma once

#include <cstdint>

namespace furby {

inline constexpr int32_t kNoPin = -1;

enum class StopMode : int32_t { kBrake, kCoast };
enum class Pull : int32_t { kDown, kUp, kNone };
enum class MicKind : int32_t { kNone, kI2s, kPdm, kAnalog };
enum class SpeakerKind : int32_t { kNone, kI2s, kDac };
enum class DockAssumption : int32_t { kUndocked, kDocked };
enum class UnknownTime : int32_t { kDay, kQuiet };

struct Settings {
  // Defaults follow docs/hardware.md §2. Unwired or undecided signals have no pin.
  struct Pins {
    int32_t eyes = 2;
    int32_t motor_pwm = 13;
    int32_t motor_in1 = 12;
    int32_t motor_in2 = 14;
    int32_t motor_stby = kNoPin;
    int32_t encoder = 18;
    int32_t sync = 32;
    int32_t ir_rx = 19;
    int32_t ir_tx = 27;
    int32_t tummy = 25;
    int32_t tongue = 26;
    int32_t back = 33;
    int32_t tilt = kNoPin;
    int32_t light = 34;
    int32_t battery = 35;
    int32_t dock = kNoPin;
    int32_t i2s_bclk = kNoPin;
    int32_t i2s_ws = kNoPin;
    int32_t i2s_din = kNoPin;
    int32_t i2s_dout = kNoPin;
    int32_t pdm_clk = kNoPin;
    int32_t pdm_data = kNoPin;
    int32_t mic_adc = kNoPin;
    int32_t dac = kNoPin;
    int32_t amp_enable = kNoPin;
  } pins;

  struct Motion {
    bool enabled = false;  // released by hand once the pin map is verified
    bool home_on_boot = true;
    bool inverted = false;
    int32_t pwm_hz = 12000;
    int32_t duty = 150;
    int32_t steps_per_rev = 416;
    int32_t tolerance = 4;
    StopMode stop_mode = StopMode::kBrake;
    int32_t stop_lead = 0;
    int32_t settle_ms = 60;
    int32_t dead_time_ms = 10;
    int32_t stall_ms = 400;
    int32_t max_run_ms = 8000;
    int32_t window_s = 60;
    int32_t window_max_ms = 20000;
    int32_t window_max_undocked_ms = 10000;
    int32_t auto_rehome = 2;
    bool sync_active_low = true;
    Pull encoder_pull = Pull::kDown;
    int32_t encoder_glitch_us = 150;
  } motion;

  struct Sense {
    bool switches_active_low = true;
    int32_t debounce_ms = 30;
    int32_t long_press_ms = 800;
    int32_t multi_gap_ms = 400;
    int32_t stroke_count = 3;
    int32_t stroke_window_ms = 2000;
    bool tilt_active_low = true;
    int32_t tilt_debounce_ms = 300;
    bool light_inverted = false;
    int32_t light_change_pct = 10;
    int32_t light_dark_pct = 8;
    int32_t light_bright_pct = 14;
    float battery_ratio = 3.2f;  // (220 k + 100 k) / 100 k
    float battery_low_v = 3.5f;
    bool dock_active_low = true;
    DockAssumption dock_assumed = DockAssumption::kUndocked;
  } sense;

  struct Eyes {
    bool pwm_usable = false;
    int32_t brightness_pct = 100;
    int32_t night_pct = 10;
  } eyes;

  struct Ir {
    int32_t carrier_hz = 38000;
    int32_t mark_us = 275;
    int32_t short_gap_us = 275;
    int32_t long_gap_us = 850;
    int32_t gap_threshold_us = 560;
  } ir;

  struct Audio {
    MicKind mic = MicKind::kNone;
    SpeakerKind speaker = SpeakerKind::kNone;
    bool mic_right_channel = false;
    int32_t mic_gain_db = 36;
    int32_t highpass_hz = 250;
    int32_t volume_min_pct = 5;
    int32_t volume_max_pct = 100;
  } audio;

  struct Voice {
    int32_t port = 10700;
    bool wake_when_docked = true;
    int32_t listen_timeout_s = 15;
    int32_t think_timeout_s = 30;
    int32_t handover_ms = 400;
  } voice;

  struct Quiet {
    bool enabled = true;
    int32_t motor_from = 8 * 60;
    int32_t motor_to = 20 * 60;
    int32_t speech_from = 8 * 60;
    int32_t speech_to = 22 * 60;
    int32_t day_from = 9 * 60;
    int32_t day_to = 19 * 60;
    int32_t shoulder_from = 8 * 60;
    int32_t shoulder_to = 20 * 60;
    int32_t volume_day_pct = 75;
    int32_t volume_shoulder_pct = 50;
    int32_t volume_night_pct = 25;
    int32_t volume_alarm_pct = 90;
    UnknownTime unknown_time = UnknownTime::kDay;
    int32_t undocked_speech_gap_s = 600;
    int32_t undocked_idle_factor = 4;
  } quiet;

  struct Behaviour {
    bool idle_enabled = true;
    int32_t idle_min_s = 15;
    int32_t idle_max_s = 60;
    int32_t sleep_after_dark_s = 60;
    int32_t reaction_gap_ms = 1500;
    bool talk_animation = true;
    int32_t diagnostics_s = 30;
  } behaviour;
};

}  // namespace furby
