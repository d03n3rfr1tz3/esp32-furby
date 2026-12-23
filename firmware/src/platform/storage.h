// Configuration documents as JSON files on LittleFS.
#pragma once

#include "furby_config/store.h"

class FlashStorage : public furby::BlobStore {
 public:
  bool begin();
  bool read(const char* name, std::string& content) override;
  bool write(const char* name, const std::string& content) override;
  bool remove(const char* name) override;

 private:
  bool mounted_ = false;
};
