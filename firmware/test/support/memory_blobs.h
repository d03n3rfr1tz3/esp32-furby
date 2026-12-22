#pragma once

#include <map>
#include <string>

#include "furby_config/store.h"

class MemoryBlobs : public furby::BlobStore {
 public:
  bool read(const char* name, std::string& content) override {
    const auto it = blobs.find(name);
    if (it == blobs.end()) return false;
    content = it->second;
    return true;
  }
  bool write(const char* name, const std::string& content) override {
    if (fail) return false;
    blobs[name] = content;
    ++writes;
    return true;
  }
  bool remove(const char* name) override { return blobs.erase(name) > 0; }

  std::map<std::string, std::string> blobs;
  int writes = 0;
  bool fail = false;
};
