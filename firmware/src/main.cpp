// ESP32 Furby — firmware entry point. Wires the platform services together; behaviour lives in
// lib/ (docs/FSD.md §6.3).

#include <Arduino.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "furby_config/store.h"
#include "furby_core/log.h"
#include "furby_version.h"
#include "platform/boot.h"
#include "platform/network.h"
#include "platform/storage.h"

namespace {

constexpr const char* kTag = "main";

FlashStorage storage;
furby::ConfigStore config_store(storage);
furby::Settings settings;
Network network;

void serialLog(furby::LogLevel level, const char* tag, const char* message) {
  static constexpr char kLetters[] = {'E', 'W', 'I', 'D'};
  Serial.printf("[%8lu] %c %s: %s\n", static_cast<unsigned long>(millis()),
                kLetters[static_cast<int>(level)], tag, message);
}

void reportIssues(const std::vector<furby::Issue>& issues) {
  for (const furby::Issue& issue : issues) {
    furby::logf(issue.error ? furby::LogLevel::kError : furby::LogLevel::kWarn, kTag, "%s: %s",
                issue.key.c_str(), issue.message.c_str());
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  furby::setLogSink(serialLog);
  FURBY_LOGI(kTag, "esp32-furby %s on %s, %lu MB flash, last reset: %s", FURBY_VERSION,
             ESP.getChipModel(), static_cast<unsigned long>(ESP.getFlashChipSize() >> 20),
             boot::resetReason());

  boot::begin();
  storage.begin();
  if (!boot::safeMode()) reportIssues(config_store.loadSettings(settings));
  network.begin([] {});
  enableLoopWDT();
}

void loop() {
  const furby::Millis now = millis();
  network.tick(now);
  boot::tick(now, network.everConnected());
  delay(10);
}
