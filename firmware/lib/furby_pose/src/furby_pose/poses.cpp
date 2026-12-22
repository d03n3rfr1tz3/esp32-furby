#include "furby_pose/poses.h"

#include <cstring>

namespace furby {
namespace {

constexpr const char* kKnownPoses[] = {"home",         "sleep",        "eyes_open", "eyes_closed",
                                       "mouth_open",   "mouth_closed", "ears_up",   "ears_down",
                                       "lean_forward", "lean_back"};
constexpr int32_t kMaxStep = 2000;

}  // namespace

bool isValidName(const char* name) {
  if (name == nullptr) return false;
  const size_t length = std::strlen(name);
  if (length == 0 || length > kMaxNameLength) return false;
  for (const char* c = name; *c != '\0'; ++c) {
    const bool ok = (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_';
    if (!ok) return false;
  }
  return true;
}

PoseTable::PoseTable() {
  for (const char* name : kKnownPoses) poses_.emplace(name, std::nullopt);
}

std::optional<int32_t> PoseTable::step(const std::string& name) const {
  const auto it = poses_.find(name);
  return it != poses_.end() ? it->second : std::nullopt;
}

bool PoseTable::set(const std::string& name, std::optional<int32_t> step) {
  if (!isValidName(name.c_str())) return false;
  if (step.has_value() && (*step < 0 || *step > kMaxStep)) return false;
  const auto it = poses_.find(name);
  if (it != poses_.end()) {
    it->second = step;
    return true;
  }
  if (poses_.size() >= kMaxPoses) return false;
  poses_.emplace(name, step);
  return true;
}

void PoseTable::toJson(JsonObject object) const {
  for (const auto& [name, step] : poses_) {
    if (step.has_value()) {
      object[name] = *step;
    } else {
      object[name] = nullptr;
    }
  }
}

std::string PoseTable::fromJson(JsonObjectConst object) {
  PoseTable parsed;
  for (const JsonPairConst entry : object) {
    const std::string name = entry.key().c_str();
    std::optional<int32_t> step;
    if (!entry.value().isNull()) {
      if (!entry.value().is<int32_t>()) return name + ": the step must be a whole number or null";
      step = entry.value().as<int32_t>();
    }
    if (!parsed.set(name, step)) return name + ": invalid name or step, or too many poses";
  }
  poses_ = std::move(parsed.poses_);
  return {};
}

}  // namespace furby
