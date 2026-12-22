// The reaction table (F-51): what the Furby does when something happens to it.
#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "furby_core/time.h"
#include "furby_eyes/eyes.h"
#include "furby_persona/mode.h"

namespace furby {

struct Reaction {
  std::string trigger;       // "back.stroke", "light.darker", "ir.hello1", "ir.any", ...
  std::optional<Mode> mode;  // empty: every mode without a row of its own
  std::string animation;
  std::string phrase;  // what Home Assistant is asked to say
  std::string sound;   // RTTTL, played locally; needs no Home Assistant
  std::optional<EyePattern> eyes;
  Millis eyes_ms = 1500;
  int ir = -1;           // message to send
  std::string set_mode;  // a mode name or "next"
  Millis cooldown = 3000;
};

// A stored document replaces the built-in table as a whole:
//   [ { "on": "back.stroke", "mode": "cute", "animation": "giggle", "eyes": "slow_pulse",
//       "eyes_ms": 2000, "phrase": "", "sound": "", "ir": "", "set_mode": "", "cooldown_ms": 5000 }
//       ]
class ReactionTable {
 public:
  ReactionTable();

  void setMinimumGap(Millis gap) { minimum_gap_ = gap; }
  // The reaction to carry out, or null: no row, still cooling down, or another reaction has
  // only just happened. A returned reaction counts as carried out.
  const Reaction* match(const std::string& trigger, Mode mode, Millis now);

  void toJson(JsonArray array) const;
  std::string fromJson(JsonArrayConst array);  // empty, or what was wrong

 private:
  struct Row {
    Reaction reaction;
    Timer cooldown;
  };
  Row* find(const std::string& trigger, Mode mode);

  std::vector<Row> rows_;
  Millis minimum_gap_ = 1500;
  Timer gap_;
};

}  // namespace furby
