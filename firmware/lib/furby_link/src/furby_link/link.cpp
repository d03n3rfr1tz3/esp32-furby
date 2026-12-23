#include "furby_link/link.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <iterator>

#include "furby_core/log.h"
#include "furby_ir/codec.h"

namespace furby {
namespace {

constexpr const char* kTag = "link";
const char* const kNothing = HomeAssistantLink::kNothing;

// One row per entity. `config` is the entity's own part of the discovery message; device,
// availability, ids and the state topic are the same for all and added in code.
struct Entity {
  const char* component;
  const char* object;
  const char* source;  // the state topic's suffix, or null
  const char* config;
};

constexpr const char* kState = "/state";
constexpr const char* kDiagnostics = "/diagnostics";

constexpr Entity kEntities[] = {
    // --- controls ---
    {"select", "mode", kState,
     R"({"name":"Mode","icon":"mdi:drama-masks","options":["normal","cute","evil"]})"},
    {"number", "volume", kState,
     R"({"name":"Volume","icon":"mdi:volume-high","min":0,"max":100,"unit_of_measurement":"%"})"},
    {"light", "eyes", kState, R"({"name":"Eyes","icon":"mdi:eye"})"},
    {"switch", "quiet_hours", kState, R"({"name":"Quiet hours","icon":"mdi:weather-night"})"},
    {"select", "animation", kState, R"({"name":"Animation","icon":"mdi:animation-play"})"},
    {"select", "infrared", kState, R"({"name":"Infrared message","icon":"mdi:remote"})"},
    {"button", "home", nullptr,
     R"({"name":"Re-home","icon":"mdi:home-search","entity_category":"config"})"},
    {"button", "restart", nullptr,
     R"({"name":"Restart","device_class":"restart","entity_category":"config"})"},
    // --- schedule ---
    {"text", "motor_from", kState, R"({"name":"Motor allowed from"})"},
    {"text", "motor_to", kState, R"({"name":"Motor allowed until"})"},
    {"text", "speech_from", kState, R"({"name":"Speech allowed from"})"},
    {"text", "speech_to", kState, R"({"name":"Speech allowed until"})"},
    {"text", "day_from", kState, R"({"name":"Day volume from"})"},
    {"text", "day_to", kState, R"({"name":"Day volume until"})"},
    {"text", "shoulder_from", kState, R"({"name":"Shoulder volume from"})"},
    {"text", "shoulder_to", kState, R"({"name":"Shoulder volume until"})"},
    {"number", "volume_day_pct", kState, R"({"name":"Volume by day"})"},
    {"number", "volume_shoulder_pct", kState, R"({"name":"Volume at the shoulders"})"},
    {"number", "volume_night_pct", kState, R"({"name":"Volume at night"})"},
    {"number", "volume_alarm_pct", kState, R"({"name":"Volume for alarms"})"},
    // --- state and health ---
    {"binary_sensor", "docked", kState, R"({"name":"Docked","device_class":"plug"})"},
    {"sensor", "assistant", kState, R"({"name":"Assistant","icon":"mdi:microphone-message"})"},
    {"sensor", "battery_voltage", kDiagnostics,
     R"({"name":"Battery voltage","device_class":"voltage","unit_of_measurement":"V",
         "state_class":"measurement","suggested_display_precision":2})"},
    {"binary_sensor", "battery_low", kDiagnostics,
     R"({"name":"Battery low","device_class":"battery"})"},
    {"sensor", "uptime", kDiagnostics,
     R"({"name":"Uptime","device_class":"duration","unit_of_measurement":"s"})"},
    {"sensor", "wifi_signal", kDiagnostics,
     R"({"name":"WiFi signal","device_class":"signal_strength","unit_of_measurement":"dBm",
         "state_class":"measurement"})"},
    {"sensor", "free_heap", kDiagnostics,
     R"({"name":"Free memory","device_class":"data_size","unit_of_measurement":"B",
         "state_class":"measurement"})"},
    {"sensor", "min_free_heap", kDiagnostics,
     R"({"name":"Lowest free memory","device_class":"data_size","unit_of_measurement":"B"})"},
    {"sensor", "min_free_stack", kDiagnostics,
     R"({"name":"Lowest free stack","device_class":"data_size","unit_of_measurement":"B"})"},
    {"sensor", "light_level", kDiagnostics,
     R"({"name":"Light level","unit_of_measurement":"%","state_class":"measurement"})"},
    {"sensor", "cam_position", kDiagnostics, R"({"name":"Cam position","icon":"mdi:cog"})"},
    {"binary_sensor", "homed", kDiagnostics, R"({"name":"Homed","icon":"mdi:home-search"})"},
    {"sensor", "motor_state", kDiagnostics, R"({"name":"Motor","icon":"mdi:engine"})"},
    {"sensor", "motor_fault", kDiagnostics,
     R"({"name":"Last motor fault","icon":"mdi:engine-off"})"},
    {"sensor", "motor_faults", kDiagnostics,
     R"({"name":"Motor faults","state_class":"total_increasing"})"},
    {"sensor", "motor_load", kDiagnostics,
     R"({"name":"Motor duty used","unit_of_measurement":"%","state_class":"measurement"})"},
    {"sensor", "microphone_level", kDiagnostics,
     R"({"name":"Microphone level","unit_of_measurement":"dB","state_class":"measurement"})"},
    {"sensor", "assistant_error", kDiagnostics,
     R"({"name":"Last assistant error","icon":"mdi:alert"})"},
    {"sensor", "audio_dropouts", kDiagnostics,
     R"({"name":"Audio dropouts","state_class":"total_increasing"})"},
    {"sensor", "loop_time", kDiagnostics,
     R"({"name":"Longest loop","device_class":"duration","unit_of_measurement":"ms"})"},
    {"sensor", "audio_time", kDiagnostics,
     R"({"name":"Longest audio block","unit_of_measurement":"µs"})"},
    {"sensor", "reset_reason", kDiagnostics, R"({"name":"Last reset"})"},
    // --- events ---
    {"event", "touched", nullptr,
     R"({"name":"Touched","icon":"mdi:hand-back-right","event_types":[
         "tummy_press","tummy_short_press","tummy_long_press","tummy_multi_press",
         "tongue_press","tongue_short_press","tongue_long_press","tongue_multi_press",
         "back_press","back_short_press","back_long_press","back_multi_press","back_stroke",
         "tilt_tipped","tilt_upright"]})"},
    {"event", "light_changed", nullptr,
     R"({"name":"Light changed","icon":"mdi:brightness-6","event_types":["brighter","darker"]})"},
    {"event", "ir_received", nullptr, R"({"name":"Infrared received","icon":"mdi:remote"})"},
    {"event", "mode_changed", nullptr,
     R"({"name":"Mode changed","icon":"mdi:drama-masks",
         "event_types":["normal","cute","evil"]})"},
    {"event", "assist", nullptr,
     R"({"name":"Conversation","icon":"mdi:microphone-message","event_types":["offline","idle",
         "listening","thinking","speaking","announcing","error","timer_finished"]})"},
    {"event", "fault", nullptr,
     R"({"name":"Fault","icon":"mdi:alert","event_types":["stall","sync_missing",
         "lost_position"]})"},
    {"event", "dock_changed", nullptr,
     R"({"name":"Dock changed","icon":"mdi:battery-charging-wireless",
         "event_types":["docked","undocked"]})"},
    {"event", "phrase_requested", nullptr,
     R"({"name":"Phrase requested","icon":"mdi:comment-quote","event_types":["requested"]})"},
};

bool isSchedule(const Entity& entity) {
  return std::strcmp(entity.component, "text") == 0 ||
         std::strncmp(entity.object, "volume_", 7) == 0;
}

}  // namespace

HomeAssistantLink::HomeAssistantLink(MqttPort& mqtt, LinkIdentity identity)
    : mqtt_(mqtt), identity_(std::move(identity)) {
  for (const char c : identity_.host) {
    const auto byte = static_cast<unsigned char>(c);
    id_ += std::isalnum(byte) != 0 ? static_cast<char>(std::tolower(byte)) : '_';
  }
  base_ = "furby/" + id_;
}

std::optional<std::string> HomeAssistantLink::commandOf(const std::string& topic) const {
  const std::string prefix = base_ + "/set/";
  if (topic.rfind(prefix, 0) != 0) return std::nullopt;
  return topic.substr(prefix.size());
}

void HomeAssistantLink::connected(LinkFeatures features) {
  features_ = std::move(features);
  online_ = true;
  next_discovery_ = 0;
  discovery_done_ = false;
  state_.clear();
  diagnostics_.clear();
}

void HomeAssistantLink::tick() {
  if (!online_ || discovery_done_) return;
  if (next_discovery_ < std::size(kEntities)) {
    if (publishDiscovery(next_discovery_)) ++next_discovery_;
    return;
  }
  if (!mqtt_.publish(availabilityTopic(), "online", true)) return;
  discovery_done_ = true;
  FURBY_LOGI(kTag, "announced %u entities", static_cast<unsigned>(std::size(kEntities)));
}

bool HomeAssistantLink::publishDiscovery(size_t index) {
  const Entity& entity = kEntities[index];
  const std::string component = entity.component;
  const std::string object = entity.object;

  JsonDocument config;
  deserializeJson(config, entity.config);
  config["unique_id"] = id_ + "_" + object;
  config["default_entity_id"] = component + "." + id_ + "_" + object;
  config["availability_topic"] = availabilityTopic();

  if (component == "event") {
    config["state_topic"] = base_ + "/event/" + object;
    if (object == "ir_received") {
      for (int i = 0; i < kIrMessages; ++i) config["event_types"].add(irMessageName(i));
    }
  } else if (entity.source != nullptr) {
    config["state_topic"] = base_ + entity.source;
    config[component == "light" ? "state_value_template" : "value_template"] =
        "{{ value_json." + object + " }}";
  }
  const bool read_only = component == "sensor" || component == "binary_sensor";
  if (!read_only && component != "event") config["command_topic"] = base_ + "/set/" + object;
  if (entity.source == kDiagnostics) config["entity_category"] = "diagnostic";
  if (isSchedule(entity)) {
    config["entity_category"] = "config";
    if (component == "text") {
      config["pattern"] = "([01][0-9]|2[0-3]):[0-5][0-9]";
      config["min"] = 5;
      config["max"] = 5;
      config["icon"] = "mdi:clock-outline";
    } else {
      config["max"] = 100;
      config["unit_of_measurement"] = "%";
      config["icon"] = "mdi:volume-medium";
    }
  }
  if (object == "animation") {
    config["options"].add(kNothing);
    for (const std::string& name : features_.animations) config["options"].add(name);
  } else if (object == "infrared") {
    config["options"].add(kNothing);
    for (int i = 0; i < kIrMessages; ++i) config["options"].add(irMessageName(i));
  } else if (object == "eyes" && features_.dimmable_eyes) {
    config["brightness_state_topic"] = base_ + kState;
    config["brightness_value_template"] = "{{ value_json.eyes_brightness }}";
    config["brightness_command_topic"] = base_ + "/set/eyes_brightness";
    config["brightness_scale"] = 100;
  }

  const JsonObject device = config["device"].to<JsonObject>();
  device["identifiers"].add(id_);
  device["name"] = identity_.host;
  device["manufacturer"] = "Tiger Electronics";
  device["model"] = "Furby (1998)";
  device["sw_version"] = identity_.version;
  device["configuration_url"] = "http://" + identity_.host + ".local/";

  std::string payload;
  serializeJson(config, payload);
  return mqtt_.publish("homeassistant/" + component + "/" + id_ + "/" + object + "/config", payload,
                       true);
}

void HomeAssistantLink::publishIfChanged(const char* suffix, const JsonDocument& value,
                                         std::string& last) {
  if (!online_ || !discovery_done_) return;
  std::string payload;
  serializeJson(value, payload);
  if (payload == last) return;
  if (mqtt_.publish(base_ + suffix, payload, true)) last = std::move(payload);
}

void HomeAssistantLink::event(const char* name, const std::string& type, const JsonDocument& data,
                              int64_t epoch) {
  if (!online_) return;
  JsonDocument message;
  message.set(data);
  message["event_type"] = type;
  message["event"] = std::string("furby.") + name;
  message["source"] = id_;
  if (epoch > 0) message["timestamp"] = epoch;
  std::string payload;
  serializeJson(message, payload);
  if (!mqtt_.publish(base_ + "/event/" + name, payload, false)) {
    FURBY_LOGW(kTag, "event %s lost", name);
  }
}

}  // namespace furby
