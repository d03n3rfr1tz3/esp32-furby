#include "storage.h"

#include <LittleFS.h>

#include "furby_core/log.h"

namespace {

constexpr const char* kTag = "storage";
constexpr const char* kPartition = "spiffs";
constexpr size_t kMaxDocument = 12 * 1024;  // what the web page may send grows a little when stored

String pathOf(const char* name) { return String("/") + name + ".json"; }

}  // namespace

bool FlashStorage::begin() {
  // Formats an empty or damaged partition; the device then runs on its defaults.
  mounted_ = LittleFS.begin(true, "/littlefs", 4, kPartition);
  if (!mounted_) FURBY_LOGE(kTag, "no file system, settings will not persist");
  return mounted_;
}

bool FlashStorage::read(const char* name, std::string& content) {
  if (!mounted_ || !LittleFS.exists(pathOf(name))) return false;
  File file = LittleFS.open(pathOf(name), "r");
  if (!file || file.size() > kMaxDocument) return false;
  content.resize(file.size());
  const size_t read = file.read(reinterpret_cast<uint8_t*>(content.data()), content.size());
  return read == content.size();
}

bool FlashStorage::write(const char* name, const std::string& content) {
  if (!mounted_ || content.size() > kMaxDocument) return false;
  const String temporary = pathOf(name) + ".new";
  File file = LittleFS.open(temporary, "w");
  if (!file) return false;
  const size_t written =
      file.write(reinterpret_cast<const uint8_t*>(content.data()), content.size());
  file.close();
  // LittleFS replaces the target atomically.
  return written == content.size() && LittleFS.rename(temporary, pathOf(name));
}

bool FlashStorage::remove(const char* name) {
  return mounted_ && LittleFS.exists(pathOf(name)) && LittleFS.remove(pathOf(name));
}
