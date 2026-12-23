#include "furby_persona/reactions.h"

#include <cstring>

#include "furby_audio/tone.h"
#include "furby_ir/codec.h"
#include "furby_pose/poses.h"

namespace furby {
namespace {

constexpr size_t kMaxReactions = 64;
constexpr size_t kMaxTrigger = 32;
constexpr size_t kMaxPhrase = 48;
constexpr size_t kMaxSound = 256;
constexpr Millis kMaxEyesMs = 60000;
constexpr Millis kMaxCooldownMs = 24 * 60 * 60 * 1000;

constexpr const char* kBuiltIn = R"([
  {"on":"tummy.press","animation":"giggle","cooldown_ms":3000},
  {"on":"tummy.press","mode":"evil","animation":"shake","eyes":"fast_blink","cooldown_ms":3000},
  {"on":"tummy.multi_press","animation":"dance","cooldown_ms":15000},
  {"on":"tummy.long_press","sound":"test:d=4,o=5,b=120:a,a6","cooldown_ms":3000},
  {"on":"back.short_press","animation":"blink","cooldown_ms":2000},
  {"on":"back.stroke","animation":"nod","cooldown_ms":5000},
  {"on":"back.stroke","mode":"cute","animation":"giggle","eyes":"slow_pulse","eyes_ms":2400,
   "cooldown_ms":5000},
  {"on":"back.stroke","mode":"evil","animation":"shake","eyes":"fast_blink","cooldown_ms":5000},
  {"on":"tongue.short_press","animation":"yawn","cooldown_ms":4000},
  {"on":"tongue.short_press","mode":"evil","animation":"sneeze","cooldown_ms":4000},
  {"on":"tongue.long_press","set_mode":"next","cooldown_ms":2000},
  {"on":"tilt.tipped","animation":"startle","cooldown_ms":8000},
  {"on":"light.brighter","animation":"blink","cooldown_ms":10000},
  {"on":"light.darker","animation":"yawn","cooldown_ms":10000},
  {"on":"ir.hello1","animation":"nod","ir":"hello2","cooldown_ms":30000},
  {"on":"ir.hello2","animation":"nod","ir":"hello3","cooldown_ms":30000},
  {"on":"ir.party1","animation":"dance","ir":"party2","cooldown_ms":30000},
  {"on":"ir.dance1","animation":"dance","ir":"dance2","cooldown_ms":30000},
  {"on":"ir.yawn","animation":"yawn","cooldown_ms":30000},
  {"on":"ir.any","animation":"startle","cooldown_ms":30000}
])";

// Reads an optional string; false when it is present but no string or too long.
bool readText(JsonVariantConst value, size_t limit, std::string& out) {
  if (value.isNull()) return true;
  if (!value.is<const char*>()) return false;
  out = value.as<const char*>();
  return out.size() <= limit;
}

bool readMillis(JsonVariantConst value, Millis limit, Millis& out) {
  if (value.isNull()) return true;
  if (!value.is<uint32_t>() || value.as<uint32_t>() > limit) return false;
  out = value.as<uint32_t>();
  return true;
}

std::string parse(JsonObjectConst source, Reaction& out) {
  if (!readText(source["on"], kMaxTrigger, out.trigger) || out.trigger.empty()) {
    return "\"on\" must name a trigger";
  }
  std::string mode;
  std::string eyes;
  std::string ir;
  if (!readText(source["mode"], 16, mode)) return "invalid mode";
  if (!mode.empty() && mode != "any") {
    out.mode = modeFromString(mode.c_str());
    if (!out.mode.has_value()) return "unknown mode " + mode;
  }
  if (!readText(source["animation"], kMaxNameLength, out.animation)) return "invalid animation";
  if (!out.animation.empty() && !isValidName(out.animation.c_str())) return "invalid animation";
  if (!readText(source["phrase"], kMaxPhrase, out.phrase)) return "invalid phrase";
  if (!readText(source["sound"], kMaxSound, out.sound)) return "invalid sound";
  if (!out.sound.empty() && !ToneGenerator().start(out.sound)) return "sound is not valid RTTTL";
  if (!readText(source["eyes"], 16, eyes)) return "invalid eyes";
  if (!eyes.empty()) {
    out.eyes = eyePatternFromString(eyes.c_str());
    if (!out.eyes.has_value()) return "unknown eye pattern " + eyes;
  }
  if (!readText(source["ir"], 16, ir)) return "invalid ir";
  if (!ir.empty()) {
    out.ir = irMessageFromName(ir.c_str()).value_or(-1);
    if (out.ir < 0) return "unknown infrared message " + ir;
  }
  if (!readText(source["set_mode"], 16, out.set_mode)) return "invalid set_mode";
  if (!out.set_mode.empty() && out.set_mode != "next" &&
      !modeFromString(out.set_mode.c_str()).has_value()) {
    return "unknown set_mode " + out.set_mode;
  }
  if (!readMillis(source["eyes_ms"], kMaxEyesMs, out.eyes_ms)) return "invalid eyes_ms";
  if (!readMillis(source["cooldown_ms"], kMaxCooldownMs, out.cooldown)) {
    return "invalid cooldown_ms";
  }
  return {};
}

}  // namespace

ReactionTable::ReactionTable() {
  JsonDocument document;
  deserializeJson(document, kBuiltIn);
  fromJson(document.as<JsonArrayConst>());
}

ReactionTable::Row* ReactionTable::find(const std::string& trigger, Mode mode) {
  Row* fallback = nullptr;
  for (Row& row : rows_) {
    if (row.reaction.trigger != trigger) continue;
    if (row.reaction.mode == mode) return &row;
    if (!row.reaction.mode.has_value() && fallback == nullptr) fallback = &row;
  }
  return fallback;
}

const Reaction* ReactionTable::match(const std::string& trigger, Mode mode, Millis now) {
  Row* row = find(trigger, mode);
  if (row == nullptr && trigger.rfind("ir.", 0) == 0) row = find("ir.any", mode);
  if (row == nullptr) return nullptr;
  if (gap_.armed() && !gap_.expired(now)) return nullptr;
  if (row->cooldown.armed() && !row->cooldown.expired(now)) return nullptr;
  row->cooldown.arm(now, row->reaction.cooldown);
  gap_.arm(now, minimum_gap_);
  return &row->reaction;
}

void ReactionTable::toJson(JsonArray array) const {
  for (const Row& row : rows_) {
    const Reaction& reaction = row.reaction;
    const JsonObject entry = array.add<JsonObject>();
    entry["on"] = reaction.trigger;
    if (reaction.mode.has_value()) entry["mode"] = toString(*reaction.mode);
    if (!reaction.animation.empty()) entry["animation"] = reaction.animation;
    if (!reaction.phrase.empty()) entry["phrase"] = reaction.phrase;
    if (!reaction.sound.empty()) entry["sound"] = reaction.sound;
    if (reaction.eyes.has_value()) {
      entry["eyes"] = toString(*reaction.eyes);
      entry["eyes_ms"] = reaction.eyes_ms;
    }
    if (reaction.ir >= 0) entry["ir"] = irMessageName(reaction.ir);
    if (!reaction.set_mode.empty()) entry["set_mode"] = reaction.set_mode;
    entry["cooldown_ms"] = reaction.cooldown;
  }
}

std::string ReactionTable::fromJson(JsonArrayConst array) {
  if (array.isNull()) return "expected a list";
  if (array.size() > kMaxReactions) return "too many reactions";
  std::vector<Row> rows;
  for (const JsonVariantConst source : array) {
    Row row;
    const std::string problem = parse(source.as<JsonObjectConst>(), row.reaction);
    if (!problem.empty()) return "entry " + std::to_string(rows.size() + 1) + ": " + problem;
    rows.push_back(std::move(row));
  }
  rows_ = std::move(rows);
  return {};
}

}  // namespace furby
