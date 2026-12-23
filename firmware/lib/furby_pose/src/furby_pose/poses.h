// Named poses: the vocabulary between "blink" and "encoder step 212" (F-11).
#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace furby {

inline constexpr size_t kMaxPoses = 32;
inline constexpr size_t kMaxNameLength = 24;

// Lower snake case, 1..kMaxNameLength characters. Names travel through JSON, MQTT and the web UI.
bool isValidName(const char* name);

// Every pose the built-in animations use exists from the start, but without a cam angle: the
// angles come from calibrating the real gearbox. An uncalibrated pose is skipped, never guessed.
class PoseTable {
 public:
  PoseTable();

  std::optional<int32_t> step(const std::string& name) const;
  bool calibrated(const std::string& name) const { return step(name).has_value(); }
  // Fails on an invalid name or a full table.
  bool set(const std::string& name, std::optional<int32_t> step);

  const std::map<std::string, std::optional<int32_t>>& all() const { return poses_; }

  // { "eyes_open": 120, "eyes_closed": null, ... }
  void toJson(JsonObject object) const;
  std::string fromJson(JsonObjectConst object);  // empty, or what was wrong

 private:
  std::map<std::string, std::optional<int32_t>> poses_;
};

}  // namespace furby
