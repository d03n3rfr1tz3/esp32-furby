#include "hal/board.h"

#include <cmath>

#include "furby_core/log.h"

using furby::kNoPin;

namespace {

constexpr const char* kTag = "board";
constexpr uint32_t kEyesPwmHz = 5000;
constexpr uint8_t kEyesPwmBits = 10;
constexpr uint32_t kRmtHz = 1000000;  // one tick is one microsecond
constexpr uint16_t kIrIdleUs = 3000;  // silence that ends a frame
constexpr uint8_t kIrGlitchUs = 3;    // the most the hardware filter can do; see decodeIr()
constexpr float kIrCarrierDuty = 0.33f;

void contactInput(int32_t pin, bool active_low) {
  if (pin == kNoPin) return;
  if (pin >= 34) {
    pinMode(pin, INPUT);  // no internal resistors there
  } else {
    pinMode(pin, active_low ? INPUT_PULLUP : INPUT_PULLDOWN);
  }
}

bool contact(int32_t pin, bool active_low) {
  return pin != kNoPin && digitalRead(pin) == (active_low ? LOW : HIGH);
}

}  // namespace

void Board::begin(const furby::Settings& settings) {
  settings_ = settings;
  const furby::Settings::Pins& pins = settings_.pins;
  const furby::Settings::Sense& sense = settings_.sense;
  contactInput(pins.tummy, sense.switches_active_low);
  contactInput(pins.tongue, sense.switches_active_low);
  contactInput(pins.back, sense.switches_active_low);
  contactInput(pins.tilt, sense.tilt_active_low);
  contactInput(pins.dock, sense.dock_active_low);

  if (pins.eyes != kNoPin) {
    eyes_pwm_ = settings_.eyes.pwm_usable && ledcAttach(pins.eyes, kEyesPwmHz, kEyesPwmBits);
    if (!eyes_pwm_) pinMode(pins.eyes, OUTPUT);
    setEyes(0);
  }
  beginIr();
}

bool Board::closed(int32_t pin) const { return contact(pin, settings_.sense.switches_active_low); }

bool Board::tilted() const { return contact(settings_.pins.tilt, settings_.sense.tilt_active_low); }

bool Board::dockSignal() const {
  return contact(settings_.pins.dock, settings_.sense.dock_active_low);
}

float Board::light() {
  if (settings_.pins.light == kNoPin) return 0;
  if (settings_.audio.mic == furby::MicKind::kAnalog) {
    const float shared = shared_adc_.light;
    return std::isnan(shared) ? 0 : shared;
  }
  return static_cast<float>(analogRead(settings_.pins.light)) / 4095.0f;
}

float Board::batteryVolts() {
  if (settings_.pins.battery == kNoPin) return 0;
  if (settings_.audio.mic == furby::MicKind::kAnalog) {
    const float shared = shared_adc_.battery_volts;
    return std::isnan(shared) ? 0 : shared;
  }
  return static_cast<float>(analogReadMilliVolts(settings_.pins.battery)) / 1000.0f;
}

void Board::setEyes(float level) {
  if (settings_.pins.eyes == kNoPin) return;
  constexpr float kFull = (1u << kEyesPwmBits) - 1;
  // Squared, because the eye judges brightness far from linearly.
  const auto duty = static_cast<uint32_t>(std::lround(level * level * kFull));
  if (duty == eyes_duty_) return;
  eyes_duty_ = duty;
  if (eyes_pwm_) {
    ledcWrite(settings_.pins.eyes, duty);
  } else {
    digitalWrite(settings_.pins.eyes, level >= 0.5f ? HIGH : LOW);
  }
}

void Board::beginIr() {
  const furby::Settings::Pins& pins = settings_.pins;
  if (pins.ir_tx != kNoPin) {
    ir_tx_ready_ = rmtInit(pins.ir_tx, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, kRmtHz) &&
                   rmtSetCarrier(pins.ir_tx, settings_.ir.carrier_hz > 0, false,
                                 std::max<int32_t>(settings_.ir.carrier_hz, 1), kIrCarrierDuty);
    if (!ir_tx_ready_) FURBY_LOGE(kTag, "infrared transmitter failed to start");
  }
  if (pins.ir_rx != kNoPin) {
    ir_rx_count_ = kIrCapture;
    ir_rx_ready_ = rmtInit(pins.ir_rx, RMT_RX_MODE, RMT_MEM_NUM_BLOCKS_1, kRmtHz) &&
                   rmtSetRxMinThreshold(pins.ir_rx, kIrGlitchUs) &&
                   rmtSetRxMaxThreshold(pins.ir_rx, kIrIdleUs) &&
                   rmtReadAsync(pins.ir_rx, ir_rx_, &ir_rx_count_);
    if (!ir_rx_ready_) FURBY_LOGE(kTag, "infrared receiver failed to start");
  }
}

bool Board::sendIr(const furby::IrFrame& frame) {
  if (!ir_tx_ready_ || !rmtTransmitCompleted(settings_.pins.ir_tx)) return false;
  for (size_t i = 0; i < frame.count; ++i) {
    ir_tx_[i].level0 = 1;
    ir_tx_[i].duration0 = frame.pulses[i].mark_us;
    ir_tx_[i].level1 = 0;
    ir_tx_[i].duration1 = frame.pulses[i].gap_us;
  }
  return rmtWriteAsync(settings_.pins.ir_tx, ir_tx_, frame.count);
}

std::optional<int> Board::receiveIr() {
  if (!ir_rx_ready_ || !rmtReceiveCompleted(settings_.pins.ir_rx)) return std::nullopt;
  furby::IrPulse pulses[kIrCapture];
  const size_t count = std::min(ir_rx_count_, kIrCapture);
  // The receiver module idles high and pulls low while it sees the carrier. A capture therefore
  // starts with a mark, and each symbol is one mark and the gap after it.
  for (size_t i = 0; i < count; ++i) {
    pulses[i].mark_us = ir_rx_[i].duration0;
    pulses[i].gap_us = ir_rx_[i].duration1;
  }
  ir_rx_count_ = kIrCapture;
  rmtReadAsync(settings_.pins.ir_rx, ir_rx_, &ir_rx_count_);
  return furby::decodeIr(pulses, count, settings_.ir);
}
