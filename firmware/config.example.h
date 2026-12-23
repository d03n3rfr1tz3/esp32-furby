// Local configuration template.
//
// Copy this file to `config.h` and fill it in. `config.h` is git-ignored and must never be
// committed — it is the only place credentials live (NFR-8).
//
//     cp firmware/config.example.h firmware/config.h
//
// Only identity, credentials and the clock belong here. Pins, calibration, schedules and
// behaviour are settings of the running device; see docs/commissioning.md.

#pragma once

// --- Identity ---------------------------------------------------------------------------
// Host name, Wyoming satellite name and Home Assistant device name in one.

#define FURBY_HOSTNAME "d03n3rFurby"

// --- WiFi -------------------------------------------------------------------------------
// Two networks, tried in turn, with automatic reconnection (F-01). Leave the secondary
// SSID empty to use only the primary.

#define FURBY_WIFI_SSID_PRIMARY "your-ssid"
#define FURBY_WIFI_PASS_PRIMARY "your-password"

#define FURBY_WIFI_SSID_SECONDARY ""
#define FURBY_WIFI_PASS_SECONDARY ""

// --- Access to the device ---------------------------------------------------------------
// For over-the-air updates, and for the web interface together with the user name "furby".
// While this still reads "change-me", both stay switched off.

#define FURBY_ADMIN_PASSWORD "change-me"

// --- MQTT -------------------------------------------------------------------------------
// The broker Home Assistant uses (ARCH-D4), by IP address or DNS name; `.local` names are not
// resolved reliably. Leave the host empty to run without.

#define FURBY_MQTT_HOST ""
#define FURBY_MQTT_PORT 1883
#define FURBY_MQTT_USER ""
#define FURBY_MQTT_PASS ""

// --- Time -------------------------------------------------------------------------------
// POSIX timezone string; the default is Central European Time with EU daylight saving.

#define FURBY_NTP_SERVER "pool.ntp.org"
#define FURBY_TIMEZONE "CET-1CEST,M3.5.0,M10.5.0/3"
