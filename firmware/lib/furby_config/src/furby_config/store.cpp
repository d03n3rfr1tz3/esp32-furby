#include "furby_config/store.h"

#include "furby_core/log.h"

namespace furby {
namespace {

constexpr const char* kTag = "config";
constexpr const char* kSettingsName = "settings";

}  // namespace

std::vector<Issue> ConfigStore::loadSettings(Settings& settings) {
  settings = Settings{};
  std::vector<Issue> issues;
  JsonDocument document;
  if (load(kSettingsName, document)) {
    issues = settingsFromJson(document.as<JsonObjectConst>(), settings);
  }
  for (Issue& issue : validateSettings(settings)) issues.push_back(std::move(issue));
  return issues;
}

bool ConfigStore::saveSettings(const Settings& settings) {
  JsonDocument document;
  settingsToJson(settings, document.to<JsonObject>(), true);
  return save(kSettingsName, document);
}

bool ConfigStore::load(const char* name, JsonDocument& document) {
  std::string content;
  if (!blobs_.read(name, content)) return false;
  const DeserializationError error = deserializeJson(document, content);
  if (error) {
    FURBY_LOGE(kTag, "%s is not valid JSON (%s), using defaults", name, error.c_str());
    document.clear();
    return false;
  }
  return true;
}

bool ConfigStore::save(const char* name, const JsonDocument& document) {
  std::string content;
  serializeJson(document, content);
  if (blobs_.write(name, content)) return true;
  FURBY_LOGE(kTag, "could not save %s", name);
  return false;
}

}  // namespace furby
