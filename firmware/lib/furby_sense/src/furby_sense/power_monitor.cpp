#include "furby_sense/power_monitor.h"

#include <cmath>

namespace furby {
namespace {

constexpr Millis kDockDebounceMs = 200;
constexpr float kBatteryTimeConstantMs = 5000;  // motor starts must not look like a flat battery
constexpr Millis kLowHoldMs = 10000;
constexpr float kRecoverVolts = 0.15f;
constexpr float kPresentVolts = 2.0f;  // less than any living cell: nothing is connected

}  // namespace

bool PowerMonitor::updateDock(Millis now, bool signal_docked) {
  if (!dock_wired_) return false;
  return dock_.update(now, signal_docked, kDockDebounceMs);
}

bool PowerMonitor::docked() const {
  return dock_wired_ ? dock_.state() : config_.dock_assumed == DockAssumption::kDocked;
}

bool PowerMonitor::updateBattery(Millis now, float pin_volts) {
  const float volts = pin_volts * config_.battery_ratio;
  if (!battery_started_) {
    battery_started_ = true;
    volts_ = volts;
    last_update_ = now;
  }
  const float dt = static_cast<float>(elapsed(now, last_update_));
  last_update_ = now;
  volts_ += (volts - volts_) * (1.0f - std::exp(-dt / kBatteryTimeConstantMs));

  if (low_) {
    if (volts_ > config_.battery_low_v + kRecoverVolts) low_ = false;
    return false;
  }
  const bool below = volts_ > kPresentVolts && volts_ < config_.battery_low_v;
  if (below && !below_) below_since_ = now;
  below_ = below;
  if (!below || elapsed(now, below_since_) < kLowHoldMs) return false;
  low_ = true;
  below_ = false;
  return true;
}

}  // namespace furby
