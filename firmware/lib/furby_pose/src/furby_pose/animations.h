// Named animations: sequences of poses with hold times (F-11).
#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <string>
#include <vector>

#include "furby_core/time.h"

namespace furby {

struct Keyframe {
  std::string pose;
  Millis hold = 0;  // stay this long after the pose was reached
};

struct Animation {
  std::string name;
  int repeat = 1;
  std::vector<Keyframe> frames;
};

// The built-in set, with any animation replaced or added by a stored document:
//   { "blink": { "repeat": 1, "frames": [["eyes_closed", 80], ["eyes_open", 0]] } }
class AnimationLibrary {
 public:
  AnimationLibrary();

  const Animation* find(const std::string& name) const;
  const std::vector<Animation>& all() const { return animations_; }

  void toJson(JsonObject object) const;
  std::string fromJson(JsonObjectConst object);  // empty, or what was wrong

 private:
  std::vector<Animation> animations_;
};

}  // namespace furby
