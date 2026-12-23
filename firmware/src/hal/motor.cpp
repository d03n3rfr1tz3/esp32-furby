#include "hal/motor.h"

#include <Arduino.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <hal/gpio_ll.h>

#include "furby_core/log.h"

using furby::kNoPin;

namespace {

constexpr const char* kTag = "motor";
constexpr uint8_t kPwmBits = 8;
constexpr int64_t kSyncDebounceUs = 2000;

struct {
  portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
  furby::CamSensor::Reading reading;
  gpio_num_t encoder_pin = GPIO_NUM_NC;
  gpio_num_t sync_pin = GPIO_NUM_NC;
  int sync_closed_level = 0;
  int64_t glitch_us = 0;
  int encoder_level = 0;
  int64_t last_edge = 0;
  int64_t last_sync_change = 0;
} cam;

void IRAM_ATTR onEncoderEdge() {
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL_ISR(&cam.lock);
  const int level = gpio_ll_get_level(&GPIO, cam.encoder_pin);
  if (level != cam.encoder_level && now - cam.last_edge >= cam.glitch_us) {
    cam.encoder_level = level;
    cam.last_edge = now;
    cam.reading.edges = cam.reading.edges + 1;
  }
  portEXIT_CRITICAL_ISR(&cam.lock);
}

// Caller holds the lock. The first change counts at once, which keeps the zero point sharp; the
// bouncing after it is ignored.
void IRAM_ATTR syncChanged(int64_t now) {
  const bool closed = gpio_ll_get_level(&GPIO, cam.sync_pin) == cam.sync_closed_level;
  if (closed == cam.reading.sync_closed || now - cam.last_sync_change < kSyncDebounceUs) return;
  cam.reading.sync_closed = closed;
  cam.last_sync_change = now;
  if (!closed) return;
  cam.reading.sync_count = cam.reading.sync_count + 1;
  cam.reading.edges_at_sync = cam.reading.edges;
}

void IRAM_ATTR onSyncChange() {
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL_ISR(&cam.lock);
  syncChanged(now);
  portEXIT_CRITICAL_ISR(&cam.lock);
}

uint8_t pinModeFor(furby::Pull pull) {
  switch (pull) {
    case furby::Pull::kUp:
      return INPUT_PULLUP;
    case furby::Pull::kDown:
      return INPUT_PULLDOWN;
    default:
      return INPUT;
  }
}

void motionTask(void* parameter) {
  const auto tick = reinterpret_cast<void (*)(uint32_t)>(parameter);
  esp_task_wdt_add(nullptr);
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    tick(millis());
    esp_task_wdt_reset();
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(1));
  }
}

}  // namespace

void Tb6612Motor::begin(const furby::Settings& settings) {
  pins_ = settings.pins;
  if (pins_.motor_pwm == kNoPin || pins_.motor_in1 == kNoPin || pins_.motor_in2 == kNoPin) return;
  for (const int32_t pin : {pins_.motor_stby, pins_.motor_in1, pins_.motor_in2, pins_.motor_pwm}) {
    if (pin == kNoPin) continue;
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }
  // Without the enable the pins stay low for good, whatever is asked of this object.
  if (!settings.motion.enabled) return;
  ready_ = ledcAttach(pins_.motor_pwm, settings.motion.pwm_hz, kPwmBits);
  if (!ready_) FURBY_LOGE(kTag, "no PWM on GPIO %d", static_cast<int>(pins_.motor_pwm));
  coast();
}

void Tb6612Motor::apply(bool in1, bool in2, uint32_t duty, bool powered) {
  if (!ready_) return;
  // Remove the drive first, so that no direction change ever happens under power.
  ledcWrite(pins_.motor_pwm, 0);
  digitalWrite(pins_.motor_in1, in1 ? HIGH : LOW);
  digitalWrite(pins_.motor_in2, in2 ? HIGH : LOW);
  if (pins_.motor_stby != kNoPin) digitalWrite(pins_.motor_stby, powered ? HIGH : LOW);
  ledcWrite(pins_.motor_pwm, duty);
}

void Tb6612Motor::drive(furby::Direction direction, uint8_t duty) {
  const bool forward = direction == furby::Direction::kForward;
  apply(forward, !forward, duty, true);
}

void Tb6612Motor::coast() { apply(false, false, 0, false); }

void Tb6612Motor::brake() { apply(true, true, (1u << kPwmBits) - 1, true); }

void CamInterrupts::begin(const furby::Settings& settings) {
  if (!settings.motion.enabled) return;
  cam.encoder_pin = static_cast<gpio_num_t>(settings.pins.encoder);
  cam.sync_pin = static_cast<gpio_num_t>(settings.pins.sync);
  cam.sync_closed_level = settings.motion.sync_active_low ? 0 : 1;
  cam.glitch_us = settings.motion.encoder_glitch_us;
  pinMode(settings.pins.encoder, pinModeFor(settings.motion.encoder_pull));
  pinMode(settings.pins.sync, settings.motion.sync_active_low ? INPUT_PULLUP : INPUT_PULLDOWN);
  delay(1);
  cam.encoder_level = digitalRead(settings.pins.encoder);
  cam.reading.sync_closed = digitalRead(settings.pins.sync) == cam.sync_closed_level;
  attachInterrupt(settings.pins.encoder, onEncoderEdge, CHANGE);
  attachInterrupt(settings.pins.sync, onSyncChange, CHANGE);
}

furby::CamSensor::Reading CamInterrupts::read() {
  portENTER_CRITICAL(&cam.lock);
  // A change that fell into the debounce time raises no further interrupt; pick it up here.
  if (cam.sync_pin != GPIO_NUM_NC) syncChanged(esp_timer_get_time());
  const Reading reading = cam.reading;
  portEXIT_CRITICAL(&cam.lock);
  return reading;
}

void startMotionTask(void (*tick)(uint32_t now_ms)) {
  xTaskCreatePinnedToCore(motionTask, "motion", 4096, reinterpret_cast<void*>(tick), 15, nullptr,
                          1);
}
