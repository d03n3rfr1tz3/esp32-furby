#include "furby_app/web_api.h"

#include <cstdlib>
#include <cstring>
#include <utility>

#include "furby_audio/tone.h"

namespace furby {
namespace {

WebReply json(const JsonDocument& document, int status = 200) {
  WebReply reply;
  reply.status = status;
  serializeJson(document, reply.body);
  return reply;
}

WebReply problem(int status, const std::string& message) {
  JsonDocument document;
  document["error"] = message;
  return json(document, status);
}

WebReply done() { return {200, "{}"}; }

void writeIssues(const std::vector<Issue>& issues, JsonArray out) {
  for (const Issue& issue : issues) {
    const JsonObject entry = out.add<JsonObject>();
    entry["error"] = issue.error;
    entry["key"] = issue.key;
    entry["message"] = issue.message;
  }
}

const char* typeName(FieldType type) {
  switch (type) {
    case FieldType::kBool:
      return "bool";
    case FieldType::kFloat:
      return "float";
    case FieldType::kEnum:
      return "choice";
    case FieldType::kPin:
      return "pin";
    case FieldType::kTimeOfDay:
      return "time";
    case FieldType::kInt:
      break;
  }
  return "int";
}

WebReply status(App& app) {
  JsonDocument document;
  JsonDocument part;
  app.describeInputs(part);
  document["inputs"] = part;
  part.clear();
  app.describeState(part);
  document["state"] = part;
  part.clear();
  app.describeHealth(part);
  document["health"] = part;
  const MotionStatus motion = app.motion().status();
  document["motion"]["position"] = motion.position;
  document["motion"]["homed"] = motion.homed;
  document["motion"]["state"] = toString(motion.state);
  document["restart_needed"] = app.restartNeeded();
  writeIssues(validateSettings(app.settings()), document["issues"].to<JsonArray>());
  return json(document);
}

void describeField(const Field& field, const Settings& settings, JsonDocument& entry) {
  static const Settings kDefaults;
  JsonDocument value;
  const JsonObject scratch = value.to<JsonObject>();
  entry["key"] = field.key;
  entry["type"] = typeName(field.type);
  writeField(settings, field, scratch);
  entry["value"] = scratch[field.key];
  writeField(kDefaults, field, scratch);
  entry["default"] = scratch[field.key];
  entry["min"] = field.min;
  entry["max"] = field.max;
  if (field.options != nullptr) entry["options"] = field.options;
  entry["unit"] = field.unit;
  entry["help"] = field.help;
  entry["restart"] = field.needs_restart;
}

WebReply getSettings(const App& app) {
  WebReply reply;
  reply.body = "[";
  reply.more = [settings = app.settings(), next = size_t{0}](std::string& piece) mutable {
    const std::span<const Field> fields = settingsFields();
    if (next >= fields.size()) return false;
    JsonDocument entry;
    describeField(fields[next++], settings, entry);
    piece.clear();
    serializeJson(entry, piece);
    piece += next < fields.size() ? ',' : ']';
    return true;
  };
  return reply;
}

WebReply postSettings(App& app, const JsonDocument& body) {
  if (!body.is<JsonObjectConst>()) return problem(400, "expected an object");
  const std::vector<Issue> issues = app.changeSettings(body.as<JsonObjectConst>());
  JsonDocument document;
  writeIssues(issues, document["issues"].to<JsonArray>());
  document["restart_needed"] = app.restartNeeded();
  return json(document, hasErrors(issues) ? 422 : 200);
}

WebReply postMotion(App& app, const JsonDocument& body) {
  app.holdStill();
  bool accepted = false;
  if (body["action"] == "home") {
    accepted = app.motion().home();
  } else if (body["action"] == "stop") {
    app.motion().stop();
    accepted = true;
  } else if (body["jog"].is<int>() && std::abs(body["jog"].as<int64_t>()) <= 1000) {
    accepted = app.motion().jog(body["jog"].as<int>());
  } else if (body["goto"].is<int>()) {
    accepted = app.motion().moveTo(body["goto"].as<int>());
  } else {
    return problem(400, "expected action, jog or goto");
  }
  return accepted ? done() : problem(409, "the motor is locked, not homed, or needs a rest");
}

WebReply postPose(App& app, const JsonDocument& body) {
  app.holdStill();
  const char* name = body["name"];
  if (!isValidName(name)) return problem(400, "a name is lower-case letters, digits and _");
  std::optional<int32_t> step;
  if (body["step"].is<int32_t>()) {
    step = body["step"].as<int32_t>();
    if (*step < 0 || *step >= app.settings().motion.steps_per_rev * 2) {
      return problem(400, "step is out of range");
    }
  } else if (!body["step"].isNull()) {
    return problem(400, "step must be a number or null");
  } else if (!std::as_const(body).as<JsonObjectConst>()["step"].isUnbound()) {
    // An explicit null forgets the position.
  } else {
    const MotionStatus status = app.motion().status();
    if (!status.homed || status.state != MotionState::kIdle) {
      return problem(409, "the position is not known; home first");
    }
    step = status.position;
  }
  if (!app.poses().set(name, step)) return problem(409, "too many poses");
  app.store(App::Document::kPoses);
  return done();
}

std::optional<App::Document> documentAt(const std::string& path) {
  if (path == "/api/poses") return App::Document::kPoses;
  if (path == "/api/animations") return App::Document::kAnimations;
  if (path == "/api/reactions") return App::Document::kReactions;
  if (path == "/api/settings") return App::Document::kSettings;
  return std::nullopt;
}

WebReply getDocument(App& app, App::Document which) {
  JsonDocument document;
  switch (which) {
    case App::Document::kPoses:
      app.poses().toJson(document.to<JsonObject>());
      break;
    case App::Document::kAnimations:
      app.animations().toJson(document.to<JsonObject>());
      break;
    case App::Document::kReactions:
      app.reactions().toJson(document.to<JsonArray>());
      break;
    default:
      return getSettings(app);
  }
  return json(document);
}

WebReply putDocument(App& app, App::Document which, const JsonDocument& body) {
  std::string error;
  switch (which) {
    case App::Document::kPoses:
      error = body.is<JsonObjectConst>() ? app.poses().fromJson(body.as<JsonObjectConst>())
                                         : "expected an object";
      break;
    case App::Document::kAnimations:
      error = body.is<JsonObjectConst>() ? app.animations().fromJson(body.as<JsonObjectConst>())
                                         : "expected an object";
      break;
    case App::Document::kReactions:
      error = app.reactions().fromJson(body.as<JsonArrayConst>());
      break;
    default:
      return problem(405, "use POST");
  }
  if (!error.empty()) return problem(422, error);
  app.store(which);
  return done();
}

}  // namespace

WebReply handleWebRequest(App& app, const std::string& method, const std::string& path,
                          const std::string& body) {
  const auto document = documentAt(path);
  if (method == "GET") {
    if (path == "/api/status") return status(app);
    return document.has_value() ? getDocument(app, *document) : problem(404, "not found");
  }
  if (method == "DELETE") {
    if (!document.has_value()) return problem(404, "not found");
    app.restoreDefaults(*document);
    return done();
  }

  JsonDocument parsed;
  if (body.size() > kMaxWebBody) return problem(413, "too large");
  if (!body.empty() && deserializeJson(parsed, body) != DeserializationError::Ok) {
    return problem(400, "not valid JSON");
  }
  if (method == "PUT") {
    return document.has_value() ? putDocument(app, *document, parsed) : problem(404, "not found");
  }
  if (method != "POST") return problem(405, "method not allowed");

  if (path == "/api/settings") return postSettings(app, parsed);
  if (path == "/api/motion") return postMotion(app, parsed);
  if (path == "/api/pose") return postPose(app, parsed);
  if (path == "/api/play") {
    // Someone is standing in front of it, which overrides the schedule.
    return app.play(parsed["animation"] | "", AnimationPriority::kCommand, Occasion::kAlarm)
               ? done()
               : problem(409, "unknown animation, or none of its poses is calibrated");
  }
  if (path == "/api/sound") {
    const std::string rtttl = parsed["rtttl"] | jingles::kTest;
    if (!ToneGenerator().start(rtttl)) return problem(422, "not valid RTTTL");
    app.playSound(rtttl);
    return done();
  }
  if (path == "/api/infrared") {
    return app.sendIr(irMessageFromName(parsed["message"]).value_or(-1))
               ? done()
               : problem(409, "unknown message, or no transmitter configured");
  }
  if (path == "/api/restart") {
    app.requestRestart();
    return done();
  }
  return problem(404, "not found");
}

WebReply handleSafeModeRequest(ConfigStore& store, Hardware& hardware, const std::string& method,
                               const std::string& path) {
  if (method == "GET" && path == "/api/status") return {200, R"({"safe_mode":true})"};
  if (method == "DELETE" && documentAt(path).has_value()) {
    store.reset(path.c_str() + std::strlen("/api/"));
    return done();
  }
  if (method == "POST" && path == "/api/restart") {
    hardware.restart();
    return done();
  }
  return problem(503, "safe mode");
}

}  // namespace furby
