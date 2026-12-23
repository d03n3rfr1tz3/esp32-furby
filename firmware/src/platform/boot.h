// Start-up safety net: failed-start counter, safe mode and image rollback (F-70).
#pragma once

#include "furby_core/time.h"
#include "furby_system/boot_guard.h"

namespace boot {

void begin();
bool safeMode();
// `reachable` means the network came up in this run. A freshly updated image is confirmed only
// then: one that cannot reach the network could never be replaced again, so the bootloader must
// be allowed to roll it back at the next reset.
void tick(furby::Millis uptime, bool reachable);
// Keeps this image for good.
void confirm();
const char* resetReason();
// The start that follows, whoever causes it, is no failed one.
void expectRestart();
// A deliberate restart is not a failed start.
[[noreturn]] void restart();

}  // namespace boot
