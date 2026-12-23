#include <ArduinoJson.h>
#include <unity.h>

#include <set>
#include <string>

#include "../support/fake_mqtt.h"
#include "furby_link/link.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

struct Rig {
  FakeMqtt mqtt;
  HomeAssistantLink link{mqtt, {"d03n3rFurby", "1.0"}};

  void announce(LinkFeatures features = {}) {
    link.connected(std::move(features));
    for (int i = 0; i < 200 && !link.announced(); ++i) link.tick();
    TEST_ASSERT_TRUE(link.announced());
  }
  JsonDocument config(const char* component, const char* object) const {
    JsonDocument document;
    const auto* message =
        mqtt.last(std::string("homeassistant/") + component + "/d03n3rfurby/" + object + "/config");
    TEST_ASSERT_NOT_NULL_MESSAGE(message, object);
    TEST_ASSERT_TRUE(message->retain);
    deserializeJson(document, message->payload);
    return document;
  }
};

}  // namespace

void test_every_entity_is_complete_and_unique() {
  Rig rig;
  rig.announce({true, {"blink", "nod"}});
  std::set<std::string> ids;
  int entities = 0;
  for (const auto& message : rig.mqtt.messages) {
    if (message.topic.rfind("homeassistant/", 0) != 0) continue;
    ++entities;
    JsonDocument config;
    TEST_ASSERT_TRUE_MESSAGE(deserializeJson(config, message.payload) == DeserializationError::Ok,
                             message.topic.c_str());
    TEST_ASSERT_TRUE_MESSAGE(config["name"].is<const char*>(), message.topic.c_str());
    TEST_ASSERT_EQUAL_STRING("furby/d03n3rfurby/availability",
                             config["availability_topic"].as<const char*>());
    TEST_ASSERT_TRUE(ids.insert(config["unique_id"].as<std::string>()).second);
    TEST_ASSERT_TRUE_MESSAGE(!config["state_topic"].isNull() || !config["command_topic"].isNull(),
                             message.topic.c_str());
    TEST_ASSERT_LESS_THAN(2048, message.payload.size());
  }
  TEST_ASSERT_GREATER_THAN(40, entities);
  TEST_ASSERT_EQUAL_STRING("online", rig.mqtt.messages.back().payload.c_str());
}

void test_select_and_light_reflect_the_configuration() {
  Rig rig;
  rig.announce({false, {"blink", "nod"}});
  const JsonDocument animation = rig.config("select", "animation");
  TEST_ASSERT_EQUAL(3, animation["options"].size());
  TEST_ASSERT_EQUAL_STRING("nod", animation["options"][2].as<const char*>());
  TEST_ASSERT_TRUE(rig.config("light", "eyes")["brightness_command_topic"].isNull());
  TEST_ASSERT_EQUAL(16, rig.config("event", "ir_received")["event_types"].size());
  rig.announce({true, {}});
  TEST_ASSERT_EQUAL(100, rig.config("light", "eyes")["brightness_scale"].as<int>());
}

void test_state_is_published_only_when_it_changes() {
  Rig rig;
  JsonDocument state;
  state["mode"] = "cute";
  rig.link.setState(state);
  TEST_ASSERT_EQUAL(0, rig.mqtt.messages.size());  // offline
  rig.announce();
  rig.link.setState(state);
  rig.link.setState(state);
  TEST_ASSERT_EQUAL(1, rig.mqtt.count("furby/d03n3rfurby/state"));
  rig.mqtt.accept = false;
  state["mode"] = "evil";
  rig.link.setState(state);
  rig.mqtt.accept = true;
  rig.link.setState(state);  // a refused message is tried again
  TEST_ASSERT_EQUAL(2, rig.mqtt.count("furby/d03n3rfurby/state"));
  rig.link.disconnected();
  rig.announce();
  rig.link.setState(state);
  TEST_ASSERT_EQUAL(3, rig.mqtt.count("furby/d03n3rfurby/state"));
}

void test_events_are_self_describing_and_never_retained() {
  Rig rig;
  rig.announce();
  JsonDocument data;
  data["which"] = "back";
  rig.link.event("touched", "back_stroke", data, 1800000000);
  const auto* message = rig.mqtt.last("furby/d03n3rfurby/event/touched");
  TEST_ASSERT_NOT_NULL(message);
  TEST_ASSERT_FALSE(message->retain);
  JsonDocument event;
  deserializeJson(event, message->payload);
  TEST_ASSERT_EQUAL_STRING("back_stroke", event["event_type"].as<const char*>());
  TEST_ASSERT_EQUAL_STRING("furby.touched", event["event"].as<const char*>());
  TEST_ASSERT_EQUAL_STRING("d03n3rfurby", event["source"].as<const char*>());
  TEST_ASSERT_EQUAL(1800000000, event["timestamp"].as<int64_t>());
  TEST_ASSERT_EQUAL_STRING("back", event["which"].as<const char*>());
}

void test_commands_are_recognised_by_topic() {
  Rig rig;
  TEST_ASSERT_EQUAL_STRING("mode", rig.link.commandOf("furby/d03n3rfurby/set/mode")->c_str());
  TEST_ASSERT_FALSE(rig.link.commandOf("furby/other/set/mode").has_value());
  TEST_ASSERT_FALSE(rig.link.commandOf("furby/d03n3rfurby/state").has_value());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_every_entity_is_complete_and_unique);
  RUN_TEST(test_select_and_light_reflect_the_configuration);
  RUN_TEST(test_state_is_published_only_when_it_changes);
  RUN_TEST(test_events_are_self_describing_and_never_retained);
  RUN_TEST(test_commands_are_recognised_by_topic);
  return UNITY_END();
}
