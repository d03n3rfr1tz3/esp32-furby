#include "hal/device.h"

#include <esp_timer.h>

#include <algorithm>

#include "audio/audio_task.h"
#include "platform/boot.h"

furby::Inputs Device::readInputs() {
  furby::Inputs inputs;
  inputs.tummy = board_.closed(pins_.tummy);
  inputs.tongue = board_.closed(pins_.tongue);
  inputs.back = board_.closed(pins_.back);
  inputs.tilted = board_.tilted();
  inputs.dock = board_.dockSignal();
  inputs.light = board_.light();
  inputs.battery_volts = board_.batteryVolts();
  return inputs;
}

furby::SystemInfo Device::systemInfo() {
  furby::SystemInfo info;
  info.uptime_s = static_cast<uint32_t>(esp_timer_get_time() / 1000000);
  info.wifi_dbm = network_.rssi();
  info.wifi_reconnects = network_.reconnects();
  info.free_heap = ESP.getFreeHeap();
  info.min_free_heap = ESP.getMinFreeHeap();
  info.min_free_stack = UINT32_MAX;
  for (const char* name : {"motion", "audio", "assist", "loopTask", "httpd", "mqtt_task"}) {
    const TaskHandle_t task = xTaskGetHandle(name);
    if (task == nullptr) continue;
    info.min_free_stack =
        std::min<uint32_t>(info.min_free_stack, uxTaskGetStackHighWaterMark(task));
  }
  info.longest_loop_ms = longest_loop_ms_;
  info.longest_audio_us = audio_task::worstBlockUs();
  info.microphone_works = audio_task::microphoneWorks();
  info.speaker_works = audio_task::speakerWorks();
  info.reset_reason = boot::resetReason();
  return info;
}

void Device::resetPeaks() {
  longest_loop_ms_ = 0;
  audio_task::resetWorstBlock();
}

// Someone asked for it over the network, so this image can be reached and replaced.
void Device::restart() {
  boot::confirm();
  boot::restart();
}
