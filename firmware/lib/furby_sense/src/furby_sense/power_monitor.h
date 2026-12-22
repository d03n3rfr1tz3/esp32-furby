// Dock state and battery voltage (HW-D5, F-63).
#pragma once

#include "furby_config/settings.h"
#include "furby_core/time.h"
#include "furby_sense/button.h"

namespace furby {

class PowerMonitor {
 public:
  void configure(const Settings::Sense& config, bool dock_wired) {
    config_ = config;
    dock_wired_ = dock_wired;
  }

  // Returns true when the dock state changed. `signal_docked` is the pin with its polarity
  // already applied; it is ignored while no dock signal is wired.
  bool updateDock(Millis now, bool signal_docked);
  // `pin_volts` is the voltage at the divider's tap. Returns true once when the battery becomes
  // low; it re-arms after a clear recovery.
  bool updateBattery(Millis now, float pin_volts);

  bool docked() const;
  bool dockWired() const { return dock_wired_; }
  float batteryVolts() const { return volts_; }
  bool batteryLow() const { return low_; }

 private:
  Settings::Sense config_;
  bool dock_wired_ = false;
  Debouncer dock_;
  bool battery_started_ = false;
  float volts_ = 0;
  bool low_ = false;
  bool below_ = false;
  Millis below_since_ = 0;
  Millis last_update_ = 0;
};

}  // namespace furby
