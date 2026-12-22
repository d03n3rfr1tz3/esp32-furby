#include "platform/mqtt.h"

#include "config.h"
#include "furby_core/log.h"

namespace {

constexpr const char* kTag = "mqtt";
// A publishing task waits for the client while that is stuck in a write. This has to stay well
// below the 5 s of the task watchdog.
constexpr int kNetworkTimeoutMs = 2500;
constexpr int kBufferSize = 1024;
constexpr uint64_t kOutboxLimit = 8192;

}  // namespace

void MqttClient::begin(const std::string& availability_topic, const std::string& command_filter,
                       Callbacks callbacks) {
  if (FURBY_MQTT_HOST[0] == '\0') {
    FURBY_LOGW(kTag, "no broker configured, running without Home Assistant controls");
    return;
  }
  availability_topic_ = availability_topic;
  command_filter_ = command_filter;
  callbacks_ = std::move(callbacks);

  esp_mqtt_client_config_t config = {};
  config.broker.address.hostname = FURBY_MQTT_HOST;
  config.broker.address.port = FURBY_MQTT_PORT;
  config.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
  if (FURBY_MQTT_USER[0] != '\0') {
    config.credentials.username = FURBY_MQTT_USER;
    config.credentials.authentication.password = FURBY_MQTT_PASS;
  }
  config.credentials.client_id = FURBY_HOSTNAME;
  config.session.keepalive = 30;
  config.session.last_will.topic = availability_topic_.c_str();
  config.session.last_will.msg = "offline";
  config.session.last_will.qos = 1;
  config.session.last_will.retain = 1;
  config.network.timeout_ms = kNetworkTimeoutMs;
  config.buffer.size = kBufferSize;
  config.outbox.limit = kOutboxLimit;
  client_ = esp_mqtt_client_init(&config);
  if (client_ == nullptr) {
    FURBY_LOGE(kTag, "could not create the client");
    return;
  }
  esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, onEvent, this);
  esp_mqtt_client_start(client_);
}

bool MqttClient::publish(const std::string& topic, const std::string& payload, bool retain) {
  return client_ != nullptr &&
         esp_mqtt_client_enqueue(client_, topic.c_str(), payload.c_str(),
                                 static_cast<int>(payload.size()), 0, retain ? 1 : 0, true) >= 0;
}

void MqttClient::onEvent(void* self, esp_event_base_t /*base*/, int32_t id, void* data) {
  auto& client = *static_cast<MqttClient*>(self);
  const auto& event = *static_cast<esp_mqtt_event_handle_t>(data);
  switch (static_cast<esp_mqtt_event_id_t>(id)) {
    case MQTT_EVENT_CONNECTED:
      FURBY_LOGI(kTag, "connected");
      esp_mqtt_client_subscribe_single(client.client_, client.command_filter_.c_str(), 1);
      client.callbacks_.on_connection(true);
      break;
    case MQTT_EVENT_DISCONNECTED:
      client.callbacks_.on_connection(false);
      break;
    case MQTT_EVENT_DATA:
      // Commands are short; one that arrives in pieces is none of ours. A retained command would
      // be carried out again at every reconnect.
      if (event.retain || event.topic_len == 0 || event.data_len != event.total_data_len) break;
      client.callbacks_.on_message(std::string(event.topic, event.topic_len),
                                   std::string(event.data, event.data_len));
      break;
    default:
      break;
  }
}
