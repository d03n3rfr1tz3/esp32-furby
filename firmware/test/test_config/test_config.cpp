#include <unity.h>

#include <algorithm>
#include <cstring>

#include "../support/memory_blobs.h"
#include "furby_config/fields.h"
#include "furby_config/store.h"

using namespace furby;

namespace {

std::string set(Settings& settings, const char* key, const char* json) {
  JsonDocument document;
  deserializeJson(document, json);
  const Field* field = findField(key);
  TEST_ASSERT_NOT_NULL_MESSAGE(field, key);
  return setField(settings, *field, document.as<JsonVariantConst>());
}

bool mentions(const std::vector<Issue>& issues, const char* key, bool error) {
  return std::any_of(issues.begin(), issues.end(),
                     [&](const Issue& i) { return i.key == key && i.error == error; });
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_defaults_are_valid_and_every_default_is_within_its_bounds() {
  const Settings defaults;
  TEST_ASSERT_FALSE(hasErrors(validateSettings(defaults)));
  JsonDocument document;
  settingsToJson(defaults, document.to<JsonObject>(), false);
  TEST_ASSERT_EQUAL(settingsFields().size(), document.as<JsonObject>().size());
  Settings copy;
  TEST_ASSERT_EQUAL(0, settingsFromJson(document.as<JsonObjectConst>(), copy).size());
}

void test_the_table_covers_the_whole_struct() {
  // Every member is four bytes, or a bool within a four-byte slot. A member without a row would
  // leave a hole, so flipping every described field must touch every offset.
  std::vector<bool> covered(sizeof(Settings) / 4, false);
  for (const Field& field : settingsFields()) covered[field.offset / 4] = true;
  TEST_ASSERT_EQUAL(0, std::count(covered.begin(), covered.end(), false));
}

void test_keys_are_unique() {
  const auto& fields = settingsFields();
  for (size_t i = 0; i < fields.size(); ++i) {
    for (size_t j = i + 1; j < fields.size(); ++j) {
      TEST_ASSERT_NOT_EQUAL(0, std::strcmp(fields[i].key, fields[j].key));
      TEST_ASSERT_NOT_EQUAL(fields[i].offset, fields[j].offset);
    }
  }
}

void test_the_motor_is_locked_by_default() { TEST_ASSERT_FALSE(Settings{}.motion.enabled); }

void test_values_are_checked_before_they_are_stored() {
  Settings s;
  TEST_ASSERT_TRUE(set(s, "motion.duty", "120").empty());
  TEST_ASSERT_EQUAL(120, s.motion.duty);
  for (const char* bad : {"999", "-1", "1.5", "\"120\"", "true", "null"}) {
    TEST_ASSERT_FALSE_MESSAGE(set(s, "motion.duty", bad).empty(), bad);
  }
  TEST_ASSERT_EQUAL(120, s.motion.duty);
  TEST_ASSERT_TRUE(set(s, "audio.mic", "\"pdm\"").empty());
  TEST_ASSERT_EQUAL(static_cast<int>(MicKind::kPdm), static_cast<int>(s.audio.mic));
  TEST_ASSERT_FALSE(set(s, "audio.mic", "\"pd\"").empty());
  TEST_ASSERT_TRUE(set(s, "quiet.motor_to", "\"21:30\"").empty());
  TEST_ASSERT_EQUAL(21 * 60 + 30, s.quiet.motor_to);
  for (const char* bad : {"\"24:00\"", "\"9:00\"", "\"12:60\"", "\"ab:cd\"", "1290"}) {
    TEST_ASSERT_FALSE_MESSAGE(set(s, "quiet.motor_to", bad).empty(), bad);
  }
  TEST_ASSERT_TRUE(set(s, "sense.battery_low_v", "3.3").empty());
  TEST_ASSERT_FALSE(set(s, "sense.battery_low_v", "9").empty());
  TEST_ASSERT_TRUE(set(s, "motion.enabled", "true").empty());
  TEST_ASSERT_FALSE(set(s, "motion.enabled", "1").empty());
}

void test_pin_conflicts_and_impossible_pins() {
  Settings s;
  s.pins.dac = 25;  // where the plan has the tummy switch
  s.audio.speaker = SpeakerKind::kDac;
  TEST_ASSERT_TRUE(mentions(validateSettings(s), "pins.dac", true));
  s.pins.tummy = 21;
  TEST_ASSERT_FALSE(hasErrors(validateSettings(s)));
  s.pins.dac = 22;
  TEST_ASSERT_TRUE(mentions(validateSettings(s), "pins.dac", true));

  s = Settings{};
  TEST_ASSERT_FALSE(mentions(validateSettings(s), "pins.motor_in1", false));
  s.pins.motor_in1 = 4;
  s.pins.tilt = 12;
  TEST_ASSERT_TRUE(mentions(validateSettings(s), "pins.tilt", false));

  s = Settings{};
  s.pins.motor_pwm = 36;
  s.pins.light = 4;
  s.pins.back = 7;
  s.pins.tilt = 39;
  s.pins.dock = 24;
  const auto issues = validateSettings(s);
  TEST_ASSERT_TRUE(mentions(issues, "pins.motor_pwm", true));
  TEST_ASSERT_TRUE(mentions(issues, "pins.light", true));
  TEST_ASSERT_TRUE(mentions(issues, "pins.back", true));
  TEST_ASSERT_TRUE(mentions(issues, "pins.dock", true));
  TEST_ASSERT_TRUE_MESSAGE(mentions(issues, "pins.tilt", false), "needs an external pull-up");
}

void test_enabled_parts_need_their_pins() {
  Settings s;
  s.audio.mic = MicKind::kI2s;
  s.audio.speaker = SpeakerKind::kI2s;
  s.motion.enabled = true;
  s.pins.sync = kNoPin;
  const auto issues = validateSettings(s);
  for (const char* key :
       {"pins.i2s_bclk", "pins.i2s_ws", "pins.i2s_din", "pins.i2s_dout", "pins.sync"}) {
    TEST_ASSERT_TRUE_MESSAGE(mentions(issues, key, true), key);
  }
}

void test_store_round_trip_keeps_only_changes() {
  MemoryBlobs blobs;
  ConfigStore store(blobs);
  Settings s;
  TEST_ASSERT_EQUAL(0, store.loadSettings(s).size());
  s.motion.duty = 99;
  s.pins.tilt = 4;
  TEST_ASSERT_TRUE(store.saveSettings(s));
  TEST_ASSERT_EQUAL_STRING("{\"pins.tilt\":4,\"motion.duty\":99}", blobs.blobs["settings"].c_str());
  Settings loaded;
  loaded.motion.duty = 1;
  store.loadSettings(loaded);
  TEST_ASSERT_EQUAL(99, loaded.motion.duty);
  TEST_ASSERT_EQUAL(4, loaded.pins.tilt);
}

void test_a_damaged_file_means_defaults() {
  MemoryBlobs blobs;
  ConfigStore store(blobs);
  Settings s;
  for (const char* content : {"", "{", "[]", "null", "{\"motion.duty\":\"x\",\"bogus\":1}"}) {
    blobs.blobs["settings"] = content;
    store.loadSettings(s);
    TEST_ASSERT_EQUAL(Settings{}.motion.duty, s.motion.duty);
  }
  const auto issues = store.loadSettings(s);
  TEST_ASSERT_EQUAL(2, issues.size());
  TEST_ASSERT_FALSE_MESSAGE(hasErrors(issues), "leftovers of another version must not lock it");
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_valid_and_every_default_is_within_its_bounds);
  RUN_TEST(test_the_table_covers_the_whole_struct);
  RUN_TEST(test_keys_are_unique);
  RUN_TEST(test_the_motor_is_locked_by_default);
  RUN_TEST(test_values_are_checked_before_they_are_stored);
  RUN_TEST(test_pin_conflicts_and_impossible_pins);
  RUN_TEST(test_enabled_parts_need_their_pins);
  RUN_TEST(test_store_round_trip_keeps_only_changes);
  RUN_TEST(test_a_damaged_file_means_defaults);
  return UNITY_END();
}
