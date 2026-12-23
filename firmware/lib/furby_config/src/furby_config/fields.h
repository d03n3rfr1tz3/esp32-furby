// Self-description of `Settings`: one row per member. Persistence, validation and the web form
// are all driven by this table, so a new setting is one struct member plus one row.
#pragma once

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "furby_config/settings.h"

namespace furby {

enum class FieldType : uint8_t { kBool, kInt, kFloat, kEnum, kPin, kTimeOfDay };

struct Field {
  const char* key;  // "group.name", also the JSON key
  size_t offset;    // into Settings
  float min;
  float max;
  const char* options;  // comma-separated names for kEnum, in enum order
  const char* unit;
  const char* help;
  FieldType type;
  bool needs_restart;
};

struct Issue {
  bool error;  // false: a warning, the configuration is still usable
  std::string key;
  std::string message;
};

std::span<const Field> settingsFields();
const Field* findField(const char* key);

// Sets one member from its JSON form. Returns an empty string or what was wrong with the value.
std::string setField(Settings& settings, const Field& field, JsonVariantConst value);
void writeField(const Settings& settings, const Field& field, JsonObject object);

// The persisted form holds only what differs from the defaults, so a better default reaches a
// device that never overrode it. Unknown or invalid entries, which another firmware version may
// have left behind, are skipped and reported as warnings.
void settingsToJson(const Settings& settings, JsonObject object, bool only_changed);
std::vector<Issue> settingsFromJson(JsonObjectConst object, Settings& settings);

// Takes over every member that may change while the firmware runs. Returns true when others
// differ, which take effect with the next restart.
bool applyLiveFields(const Settings& from, Settings& to);

// Checks that no single field can answer: shared pins, input-only pins, missing pins.
std::vector<Issue> validateSettings(const Settings& settings);
bool hasErrors(const std::vector<Issue>& issues);

// "HH:MM" <-> minute of the day. `parse` returns -1 for anything else.
std::string formatTimeOfDay(int32_t minute);
int32_t parseTimeOfDay(const char* text);

}  // namespace furby
