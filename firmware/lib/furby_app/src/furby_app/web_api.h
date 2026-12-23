// The JSON interface behind the web page, free of any HTTP server so that it can be tested.
//
//   GET  /api/status                    state, health, motion and what is wrong
//   GET  /api/settings                  the self-describing list of all settings
//   POST /api/settings                  { "motion.duty": 140, ... }
//   GET  /api/poses|animations|reactions   PUT replaces, DELETE restores the defaults
//   POST /api/pose                      { "name": "home", "step": 12 | null }; no step: here
//   POST /api/motion                    { "action": "home" | "stop" } | { "jog": -5 } |
//                                       { "goto": 120 }
//   POST /api/play                      { "animation": "blink" }
//   POST /api/sound                     { "rtttl": "..." }; empty: the test tone
//   POST /api/infrared                  { "message": "hello1" }
//   POST /api/restart
#pragma once

#include <functional>
#include <string>

#include "furby_app/app.h"

namespace furby {

struct WebReply {
  int status = 200;
  std::string body;
  // A reply too large to build in the memory of an ESP32 continues here: call it for one piece
  // after the other until it returns false. It needs no lock.
  std::function<bool(std::string& piece)> more = nullptr;
};

inline constexpr size_t kMaxWebBody = 8192;

WebReply handleWebRequest(App& app, const std::string& method, const std::string& path,
                          const std::string& body);

// What remains of it in safe mode, where nothing is loaded that might be at fault: restoring
// defaults and restarting.
WebReply handleSafeModeRequest(ConfigStore& store, Hardware& hardware, const std::string& method,
                               const std::string& path);

}  // namespace furby
