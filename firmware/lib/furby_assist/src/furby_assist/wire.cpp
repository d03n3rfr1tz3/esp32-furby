#include "furby_assist/wire.h"

#include <algorithm>
#include <cstring>

namespace furby {

size_t EventReader::feed(const uint8_t* bytes, size_t size, EventHandler& handler) {
  size_t used = 0;
  while (used < size && !failed_) {
    const uint8_t* at = bytes + used;
    const size_t left = size - used;
    switch (stage_) {
      case Stage::kHeader: {
        const auto* end = static_cast<const uint8_t*>(std::memchr(at, '\n', left));
        const size_t n = end != nullptr ? static_cast<size_t>(end - at) : left;
        if (buffer_.size() + n > kMaxHeader) {
          failed_ = true;
          break;
        }
        buffer_.append(reinterpret_cast<const char*>(at), n);
        used += n;
        if (end == nullptr) break;
        ++used;  // the newline
        if (!parseHeader()) {
          failed_ = true;
          break;
        }
        buffer_.clear();
        stage_ = Stage::kData;
        if (data_left_ == 0) deliver(handler);
        break;
      }
      case Stage::kData: {
        const size_t n = std::min(left, data_left_);
        if (!data_skipped_) buffer_.append(reinterpret_cast<const char*>(at), n);
        used += n;
        data_left_ -= n;
        if (data_left_ == 0) deliver(handler);
        break;
      }
      case Stage::kPayload: {
        const size_t taken = handler.onPayload(at, std::min(left, payload_left_));
        used += taken;
        payload_left_ -= taken;
        if (payload_left_ == 0) {
          stage_ = Stage::kHeader;
        } else if (taken == 0) {
          return used;
        }
        break;
      }
    }
  }
  return used;
}

bool EventReader::parseHeader() {
  JsonDocument header;
  if (deserializeJson(header, buffer_) != DeserializationError::Ok) return false;
  if (!header["type"].is<const char*>()) return false;
  type_ = header["type"].as<const char*>();
  data_.clear();
  data_.set(header["data"]);
  const int64_t data_length = header["data_length"] | static_cast<int64_t>(0);
  const int64_t payload_length = header["payload_length"] | static_cast<int64_t>(0);
  if (data_length < 0 || data_length > static_cast<int64_t>(kMaxPayload)) return false;
  if (payload_length < 0 || payload_length > static_cast<int64_t>(kMaxPayload)) return false;
  data_left_ = static_cast<size_t>(data_length);
  data_skipped_ = data_left_ > kMaxData;
  payload_left_ = static_cast<size_t>(payload_length);
  return true;
}

void EventReader::deliver(EventHandler& handler) {
  if (!buffer_.empty()) {
    if (deserializeJson(data_, buffer_) != DeserializationError::Ok) data_.clear();
    buffer_.clear();
    buffer_.shrink_to_fit();
  }
  stage_ = payload_left_ > 0 ? Stage::kPayload : Stage::kHeader;
  handler.onEvent(type_, data_.as<JsonVariantConst>(), payload_left_);
}

void appendEvent(std::string& out, const char* type, JsonObjectConst data, const uint8_t* payload,
                 size_t payload_size) {
  JsonDocument header;
  header["type"] = type;
  header["version"] = "1.0.0";
  if (!data.isNull()) header["data"] = data;
  if (payload_size > 0) header["payload_length"] = payload_size;
  std::string line;
  serializeJson(header, line);
  out += line;
  out += '\n';
  if (payload_size > 0) out.append(reinterpret_cast<const char*>(payload), payload_size);
}

}  // namespace furby
