// Controls, state and events for Home Assistant over MQTT with discovery (ARCH-D4, FSD §10).
//
// Topics, with <id> being the lower-case host name:
//   furby/<id>/availability      online | offline (last will)
//   furby/<id>/state             retained JSON: everything that can be controlled
//   furby/<id>/diagnostics       retained JSON: health
//   furby/<id>/event/<name>      JSON, never retained
//   furby/<id>/set/<control>     commands
#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace furby {

class MqttPort {
 public:
  virtual ~MqttPort() = default;
  // Queues a message; false when that is not possible right now.
  virtual bool publish(const std::string& topic, const std::string& payload, bool retain) = 0;
};

struct LinkIdentity {
  std::string host;
  std::string version;
};

// Which entities make sense depends on the configuration.
struct LinkFeatures {
  bool dimmable_eyes = false;
  std::vector<std::string> animations;
};

class HomeAssistantLink {
 public:
  // The option of a select that stands for "nothing at the moment"; Home Assistant reserves
  // "none" for an unknown state.
  static constexpr const char* kNothing = "idle";

  HomeAssistantLink(MqttPort& mqtt, LinkIdentity identity);

  const std::string& baseTopic() const { return base_; }
  std::string availabilityTopic() const { return base_ + "/availability"; }
  std::string commandFilter() const { return base_ + "/set/#"; }
  // The control a topic addresses, or nothing if it is not one of ours.
  std::optional<std::string> commandOf(const std::string& topic) const;

  // Call when the connection is (re-)established: everything is announced again.
  void connected(LinkFeatures features);
  void disconnected() { online_ = false; }
  bool online() const { return online_; }
  // All entities are known to Home Assistant.
  bool announced() const { return online_ && discovery_done_; }

  // Sends one discovery message per call until all are out, then nothing.
  void tick();

  // Published when it differs from what was published last.
  void setState(const JsonDocument& state) { publishIfChanged("/state", state, state_); }
  void setDiagnostics(const JsonDocument& values) {
    publishIfChanged("/diagnostics", values, diagnostics_);
  }

  // `name` is the event without its "furby." prefix, `type` one of its event types. Events from
  // while the link was down are lost on purpose; nobody wants to hear about them later.
  void event(const char* name, const std::string& type, const JsonDocument& data, int64_t epoch);

 private:
  void publishIfChanged(const char* suffix, const JsonDocument& value, std::string& last);
  bool publishDiscovery(size_t index);

  MqttPort& mqtt_;
  LinkIdentity identity_;
  std::string id_;
  std::string base_;
  LinkFeatures features_;
  bool online_ = false;
  size_t next_discovery_ = 0;
  bool discovery_done_ = false;
  std::string state_;
  std::string diagnostics_;
};

}  // namespace furby
