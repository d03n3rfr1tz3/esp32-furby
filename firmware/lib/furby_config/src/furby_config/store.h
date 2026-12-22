// Loads and saves the documents that make up the device's configuration.
#pragma once

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "furby_config/fields.h"

namespace furby {

// Named blobs on whatever the platform offers. `write` must be atomic: after a power cut the
// blob holds either the old or the new content, never a mixture.
class BlobStore {
 public:
  virtual ~BlobStore() = default;
  virtual bool read(const char* name, std::string& content) = 0;
  virtual bool write(const char* name, const std::string& content) = 0;
  virtual bool remove(const char* name) = 0;
};

class ConfigStore {
 public:
  explicit ConfigStore(BlobStore& blobs) : blobs_(blobs) {}

  // Starts from the defaults and applies the stored overrides. Returned issues cover both bad
  // entries and the result of `validateSettings`.
  std::vector<Issue> loadSettings(Settings& settings);
  bool saveSettings(const Settings& settings);

  // Free-form documents (poses, animations, reactions). `load` is false when there is none or
  // it does not parse.
  bool load(const char* name, JsonDocument& document);
  bool save(const char* name, const JsonDocument& document);
  bool reset(const char* name) { return blobs_.remove(name); }

 private:
  BlobStore& blobs_;
};

}  // namespace furby
