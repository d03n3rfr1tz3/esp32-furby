// WiFi, clock and over-the-air updates.
#pragma once

#include <Arduino.h>

#include <functional>

#include "furby_core/time.h"
#include "furby_system/link_supervisor.h"

class Network {
 public:
  Network();

  // `on_update` runs before an update is written; it must bring the hardware to rest.
  void begin(std::function<void()> on_update);
  void tick(furby::Millis now);

  bool connected() const { return connected_; }
  bool everConnected() const { return ever_connected_; }
  int rssi() const;
  uint32_t reconnects() const { return supervisor_.reconnects(); }

  static furby::LocalTime localTime();
  // False while the password is still the placeholder; remote access then stays off.
  static bool adminEnabled();

 private:
  void connect(int network);
  void startServices();

  furby::LinkSupervisor supervisor_;
  std::function<void()> on_update_;
  bool connected_ = false;
  bool ever_connected_ = false;
  bool services_started_ = false;
};
