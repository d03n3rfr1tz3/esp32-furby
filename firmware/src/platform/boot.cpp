#include "boot.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_ota_ops.h>

#include <optional>

#include "furby_core/log.h"

// Overrides a weak symbol of the Arduino core, which otherwise confirms every image at once.
extern "C" bool verifyRollbackLater() { return true; }

namespace boot {
namespace {

constexpr const char* kTag = "boot";
constexpr const char* kNamespace = "boot";
constexpr const char* kKey = "failed";

std::optional<furby::BootGuard> guard;
bool confirmed = false;

void storeCounter(uint32_t value) {
  Preferences preferences;
  if (!preferences.begin(kNamespace, false)) return;
  preferences.putUInt(kKey, value);
  preferences.end();
}

uint32_t loadCounter() {
  Preferences preferences;
  if (!preferences.begin(kNamespace, false)) return 0;
  const uint32_t value = preferences.getUInt(kKey, 0);
  preferences.end();
  return value;
}

}  // namespace

void begin() {
  guard.emplace(loadCounter());
  storeCounter(guard->counter());
  if (guard->safeMode()) FURBY_LOGE(kTag, "repeated failed starts, entering safe mode");
}

bool safeMode() { return guard.has_value() && guard->safeMode(); }

void tick(furby::Millis uptime, bool reachable) {
  if (guard->tick(uptime)) storeCounter(guard->counter());
  if (reachable && guard->counter() == 0) confirm();
}

void confirm() {
  if (confirmed) return;
  confirmed = true;
  esp_ota_mark_app_valid_cancel_rollback();
  FURBY_LOGI(kTag, "this image is confirmed");
}

const char* resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      return "power_on";
    case ESP_RST_SW:
      return "restart";
    case ESP_RST_PANIC:
      return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      return "watchdog";
    case ESP_RST_BROWNOUT:
      return "brownout";
    default:
      return "other";
  }
}

void expectRestart() { storeCounter(0); }

void restart() {
  expectRestart();
  ESP.restart();
  for (;;) {
  }
}

}  // namespace boot
