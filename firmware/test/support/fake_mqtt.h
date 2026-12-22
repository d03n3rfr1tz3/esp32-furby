// An MQTT client without a broker.
#pragma once

#include <string>
#include <vector>

#include "furby_link/link.h"

class FakeMqtt : public furby::MqttPort {
 public:
  struct Message {
    std::string topic;
    std::string payload;
    bool retain;
  };
  bool publish(const std::string& topic, const std::string& payload, bool retain) override {
    if (!accept) return false;
    messages.push_back({topic, payload, retain});
    return true;
  }
  const Message* last(const std::string& topic) const {
    for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
      if (it->topic == topic) return &*it;
    }
    return nullptr;
  }
  int count(const std::string& topic) const {
    int n = 0;
    for (const Message& message : messages) n += message.topic == topic ? 1 : 0;
    return n;
  }
  std::vector<Message> messages;
  bool accept = true;
};
