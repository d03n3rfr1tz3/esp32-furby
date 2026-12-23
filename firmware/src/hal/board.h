// Everything on the board except the motor and the audio path: switches, light, battery, dock,
// eyes and infrared. Polarity is dealt with here; the layers above see "closed" and "docked".
#pragma once

#include <Arduino.h>

#include <atomic>
#include <optional>

#include "furby_config/settings.h"
#include "furby_core/time.h"
#include "furby_ir/codec.h"

// Light and battery share ADC1 with an analogue microphone. While that one samples continuously,
// it owns the converter and leaves the two readings here; NAN means "read them yourself".
struct SharedAdc {
  std::atomic<float> light{NAN};
  std::atomic<float> battery_volts{NAN};
};

class Board {
 public:
  Board(SharedAdc& shared_adc) : shared_adc_(shared_adc) {}
  void begin(const furby::Settings& settings);

  bool closed(int32_t pin) const;  // a switch, false when not wired
  bool tilted() const;
  bool dockSignal() const;
  float light();         // 0 dark .. 1 bright
  float batteryVolts();  // at the divider's tap

  void setEyes(float level);  // 0..1

  bool sendIr(const furby::IrFrame& frame);
  // The message number of a frame received since the last call.
  std::optional<int> receiveIr();

 private:
  void beginIr();

  SharedAdc& shared_adc_;
  furby::Settings settings_;
  bool eyes_pwm_ = false;
  uint32_t eyes_duty_ = UINT32_MAX;

  bool ir_tx_ready_ = false;
  bool ir_rx_ready_ = false;
  rmt_data_t ir_tx_[furby::kIrMaxPulses + 1];
  static constexpr size_t kIrCapture = furby::kIrCapture;  // one block of RMT memory
  rmt_data_t ir_rx_[kIrCapture];
  size_t ir_rx_count_ = 0;
};
