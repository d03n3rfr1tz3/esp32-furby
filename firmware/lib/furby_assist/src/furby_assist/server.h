// The satellite's TCP side. Uses only the socket calls that lwIP and Linux share, so the same code
// runs on the device and in the simulator.
//
// Home Assistant opens further short-lived connections just to ask for `info`; the one that sends
// `run-satellite` is the active one, and a newer one takes over from an older one.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "furby_assist/session.h"
#include "furby_assist/wire.h"
#include "furby_core/time.h"

namespace furby {

struct SatelliteIdentity {
  std::string name;
  std::string version;
};

class SatelliteServer {
 public:
  SatelliteServer(SatelliteSession& session, SatelliteIdentity identity)
      : session_(session), identity_(std::move(identity)) {}
  ~SatelliteServer();
  SatelliteServer(const SatelliteServer&) = delete;
  SatelliteServer& operator=(const SatelliteServer&) = delete;

  // Port 0 picks a free one; `port()` tells which.
  bool listen(uint16_t port);
  uint16_t port() const { return port_; }

  // One round of network and session work. Waits up to `timeout_ms` for something to happen.
  void poll(Millis now, int timeout_ms);

 private:
  static constexpr size_t kMaxConnections = 4;
  static constexpr size_t kInputSize = 1460;

  struct Connection : public EventHandler {
    void onEvent(const std::string& type, JsonVariantConst data, size_t payload_size) override;
    size_t onPayload(const uint8_t* data, size_t size) override;

    SatelliteServer* server = nullptr;
    int fd = -1;
    EventReader reader;
    std::string output;
    std::array<uint8_t, kInputSize> input{};
    size_t input_size = 0;  // received but not consumed yet
    size_t input_used = 0;
    Millis last_heard = 0;
  };

  void acceptOne();
  void receive(Connection& connection);
  void consume(Connection& connection);
  void transmit(Connection& connection);
  void drop(Connection& connection);
  void activate(Connection& connection);
  std::string info() const;

  SatelliteSession& session_;
  SatelliteIdentity identity_;
  int listener_ = -1;
  uint16_t port_ = 0;
  Millis now_ = 0;
  std::array<Connection, kMaxConnections> connections_;
  Connection* active_ = nullptr;
};

}  // namespace furby
