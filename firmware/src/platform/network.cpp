#include "network.h"

#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_sntp.h>
#include <time.h>

#include "config.h"
#include "furby_core/log.h"
#include "platform/boot.h"

namespace {

constexpr const char* kTag = "network";
constexpr time_t kPlausibleEpoch = 1700000000;  // anything earlier is an unset clock

struct Credentials {
  const char* ssid;
  const char* password;
};

constexpr Credentials kNetworks[] = {
    {FURBY_WIFI_SSID_PRIMARY, FURBY_WIFI_PASS_PRIMARY},
    {FURBY_WIFI_SSID_SECONDARY, FURBY_WIFI_PASS_SECONDARY},
};

int configuredNetworks() {
  int count = 0;
  for (const Credentials& network : kNetworks) count += network.ssid[0] != '\0' ? 1 : 0;
  return count;
}

}  // namespace

Network::Network() : supervisor_(configuredNetworks()) {}

bool Network::adminEnabled() {
  return strlen(FURBY_ADMIN_PASSWORD) > 0 && strcmp(FURBY_ADMIN_PASSWORD, "change-me") != 0;
}

void Network::begin(uint16_t wyoming_port, std::function<void()> on_update) {
  wyoming_port_ = wyoming_port;
  on_update_ = std::move(on_update);
  WiFi.persistent(false);
  WiFi.setHostname(FURBY_HOSTNAME);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);  // the supervisor decides
  // Modem sleep adds up to 100 ms of latency per packet, which the audio stream cannot absorb.
  WiFi.setSleep(false);
  configTzTime(FURBY_TIMEZONE, FURBY_NTP_SERVER);
}

void Network::connect(int network) {
  const Credentials& target =
      network == 0 && kNetworks[0].ssid[0] == '\0' ? kNetworks[1] : kNetworks[network];
  FURBY_LOGI(kTag, "connecting to network %d", network + 1);
  WiFi.disconnect();
  WiFi.begin(target.ssid, target.password);
}

void Network::tick(furby::Millis now) {
  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !connected_) {
    ever_connected_ = true;
    FURBY_LOGI(kTag, "connected as %s, %d dBm", WiFi.localIP().toString().c_str(), rssi());
    startServices();
  }
  connected_ = connected;

  switch (supervisor_.tick(now, connected)) {
    case furby::LinkSupervisor::Action::kNone:
      break;
    case furby::LinkSupervisor::Action::kConnect:
      connect(supervisor_.network());
      break;
    case furby::LinkSupervisor::Action::kResetRadio:
      FURBY_LOGW(kTag, "no network, resetting the radio");
      WiFi.mode(WIFI_OFF);
      WiFi.mode(WIFI_STA);
      WiFi.setSleep(false);
      break;
    case furby::LinkSupervisor::Action::kRestart:
      FURBY_LOGE(kTag, "network lost for too long, restarting");
      if (on_update_) on_update_();
      boot::restart();
      break;
  }
  if (connected && adminEnabled()) ArduinoOTA.handle();
}

void Network::startServices() {
  if (services_started_) return;
  services_started_ = true;
  if (adminEnabled()) {
    ArduinoOTA.setHostname(FURBY_HOSTNAME);
    ArduinoOTA.setPassword(FURBY_ADMIN_PASSWORD);
    ArduinoOTA.onStart([this] {
      FURBY_LOGI(kTag, "update started");
      updating_ = true;
      if (on_update_) on_update_();
    });
    // The new image deserves a normal start, even if it was sent to a device in safe mode.
    ArduinoOTA.onEnd(boot::expectRestart);
    ArduinoOTA.onProgress([](unsigned, unsigned) { feedLoopWDT(); });
    ArduinoOTA.onError([this](ota_error_t error) {
      FURBY_LOGE(kTag, "update failed (%d)", static_cast<int>(error));
      // Once it has begun, the hardware is at rest for good: start over with the working image.
      // Anything before that, a wrong password above all, must not have an effect.
      if (updating_) boot::restart();
    });
    ArduinoOTA.begin();  // brings up mDNS as well
  } else {
    FURBY_LOGW(kTag, "FURBY_ADMIN_PASSWORD is not set: no updates, no web interface");
    MDNS.begin(FURBY_HOSTNAME);
  }
  if (wyoming_port_ != 0) MDNS.addService("wyoming", "tcp", wyoming_port_);
}

int Network::rssi() const { return WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }

furby::LocalTime Network::localTime() {
  furby::LocalTime result;
  const time_t now = time(nullptr);
  if (now < kPlausibleEpoch) return result;
  tm local{};
  localtime_r(&now, &local);
  result.valid = true;
  result.minute_of_day = local.tm_hour * 60 + local.tm_min;
  result.epoch = now;
  return result;
}
