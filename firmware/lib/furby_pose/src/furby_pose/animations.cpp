#include "furby_pose/animations.h"

#include <algorithm>

#include "furby_pose/poses.h"

namespace furby {
namespace {

constexpr size_t kMaxAnimations = 32;
constexpr size_t kMaxFrames = 24;
constexpr int kMaxRepeat = 20;
constexpr Millis kMaxHold = 30000;

std::vector<Animation> builtIn() {
  return {
      {"blink", 1, {{"eyes_closed", 60}, {"eyes_open", 0}}},
      {"nod", 2, {{"lean_forward", 120}, {"lean_back", 120}}},
      {"shake", 3, {{"ears_up", 60}, {"ears_down", 60}}},
      {"yawn", 1, {{"mouth_open", 900}, {"eyes_closed", 500}, {"eyes_open", 0}}},
      {"dance",
       4,
       {{"lean_forward", 100}, {"ears_up", 100}, {"lean_back", 100}, {"ears_down", 100}}},
      {"startle", 1, {{"eyes_open", 0}, {"ears_up", 800}, {"home", 0}}},
      {"sneeze", 1, {{"lean_back", 500}, {"mouth_open", 80}, {"lean_forward", 300}, {"home", 0}}},
      {"giggle", 3, {{"mouth_open", 80}, {"mouth_closed", 80}}},
      {"listen", 1, {{"ears_up", 0}}},
      {"think", 1, {{"eyes_closed", 0}}},
      {"rest", 1, {{"home", 0}}},
      {"fall_asleep", 1, {{"eyes_closed", 700}, {"eyes_open", 500}, {"sleep", 0}}},
      {"wake_up", 1, {{"eyes_open", 400}, {"ears_up", 300}, {"home", 0}}},
  };
}

std::string parseAnimation(const char* name, JsonVariantConst source, Animation& out) {
  if (!isValidName(name)) return "invalid animation name";
  const std::string prefix = std::string(name) + ": ";
  out.name = name;
  out.repeat = source["repeat"] | 1;
  if (out.repeat < 1 || out.repeat > kMaxRepeat) return prefix + "repeat must be 1..20";
  const JsonArrayConst frames = source["frames"];
  if (frames.isNull() || frames.size() == 0 || frames.size() > kMaxFrames) {
    return prefix + "needs 1..24 frames";
  }
  for (const JsonVariantConst frame : frames) {
    const char* pose = frame[0];
    if (!isValidName(pose) || !frame[1].is<uint32_t>() || frame[1].as<uint32_t>() > kMaxHold) {
      return prefix + "a frame is [\"pose\", hold_ms]";
    }
    out.frames.push_back({pose, frame[1].as<uint32_t>()});
  }
  return {};
}

}  // namespace

AnimationLibrary::AnimationLibrary() : animations_(builtIn()) {}

const Animation* AnimationLibrary::find(const std::string& name) const {
  const auto it = std::find_if(animations_.begin(), animations_.end(),
                               [&](const Animation& a) { return a.name == name; });
  return it != animations_.end() ? &*it : nullptr;
}

void AnimationLibrary::toJson(JsonObject object) const {
  for (const Animation& animation : animations_) {
    const JsonObject entry = object[animation.name].to<JsonObject>();
    entry["repeat"] = animation.repeat;
    const JsonArray frames = entry["frames"].to<JsonArray>();
    for (const Keyframe& frame : animation.frames) {
      const JsonArray pair = frames.add<JsonArray>();
      pair.add(frame.pose);
      pair.add(frame.hold);
    }
  }
}

std::string AnimationLibrary::fromJson(JsonObjectConst object) {
  std::vector<Animation> merged = builtIn();
  for (const JsonPairConst entry : object) {
    Animation parsed;
    std::string problem = parseAnimation(entry.key().c_str(), entry.value(), parsed);
    if (!problem.empty()) return problem;
    const auto it = std::find_if(merged.begin(), merged.end(),
                                 [&](const Animation& a) { return a.name == parsed.name; });
    if (it != merged.end()) {
      *it = std::move(parsed);
    } else {
      merged.push_back(std::move(parsed));
    }
  }
  if (merged.size() > kMaxAnimations) return "too many animations";
  animations_ = std::move(merged);
  return {};
}

}  // namespace furby
