// The MQTT connection, on top of the client that ships with ESP-IDF.
#pragma once

#include <mqtt_client.h>

#include <functional>
#include <string>

#include "furby_link/link.h"

class MqttClient : public furby::MqttPort {
 public:
  struct Callbacks {  // called from the client's own task
    std::function<void(bool connected)> on_connection;
    std::function<void(std::string topic, std::string payload)> on_message;
  };

  // Stays off while no broker is configured.
  void begin(const std::string& availability_topic, const std::string& command_filter,
             Callbacks callbacks);
  bool publish(const std::string& topic, const std::string& payload, bool retain) override;

 private:
  static void onEvent(void* self, esp_event_base_t base, int32_t id, void* data);

  esp_mqtt_client_handle_t client_ = nullptr;
  std::string availability_topic_;
  std::string command_filter_;
  Callbacks callbacks_;
};
