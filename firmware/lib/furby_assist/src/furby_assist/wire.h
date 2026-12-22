// The Wyoming wire format: one JSON line per event, optionally followed by JSON data and a binary
// payload whose lengths the line announces.
#pragma once

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace furby {

class EventHandler {
 public:
  virtual ~EventHandler() = default;
  virtual void onEvent(const std::string& type, JsonVariantConst data, size_t payload_size) = 0;
  // Payload bytes as they arrive, never collected in memory. Returns how many were taken; the
  // rest is offered again later, which is how a full speaker buffer slows the sender down.
  virtual size_t onPayload(const uint8_t* data, size_t size) = 0;
};

// Incremental parser for one connection. Everything it reads comes from the network and is
// therefore bounded.
class EventReader {
 public:
  static constexpr size_t kMaxHeader = 4096;
  static constexpr size_t kMaxData = 16384;  // longer data is skipped, the event still delivered
  static constexpr size_t kMaxPayload = 1u << 20;

  // Returns how many bytes were used. Fewer than `size` means the handler is not ready for more
  // payload, or the stream is broken (`failed`).
  size_t feed(const uint8_t* bytes, size_t size, EventHandler& handler);
  bool failed() const { return failed_; }

 private:
  enum class Stage : uint8_t { kHeader, kData, kPayload };

  bool parseHeader();
  void deliver(EventHandler& handler);

  Stage stage_ = Stage::kHeader;
  bool failed_ = false;
  std::string buffer_;
  std::string type_;
  JsonDocument data_;
  size_t data_left_ = 0;
  bool data_skipped_ = false;
  size_t payload_left_ = 0;
};

// Appends one encoded event to `out`.
void appendEvent(std::string& out, const char* type, JsonObjectConst data = {},
                 const uint8_t* payload = nullptr, size_t payload_size = 0);

}  // namespace furby
