// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rejoin.h — when the app itself rejoins the stored network (rule 43).
//
// RC6 bug: after a router restart the panel stayed offline until the network
// was re-selected by hand. The core reconnects on its own only for the
// reasons `_is_staReconnectableReason()` lists (arduino-esp32 3.3.10
// STA.cpp:66-92, used at :164); one disconnect for any other reason -- an
// AUTH_FAIL from a router whose authenticator is not up yet is the likely
// one -- ends its reconnection for good. The app had no rejoin of its own,
// and a boot whose 15 s connect failed said "offline until provisioned" and
// meant it.
//
// This module decides when loop() calls WiFi.begin() with the stored
// credentials: never while the link is up, never with no stored network,
// never while another owner (the Wi-Fi screen, which stops the station to
// scan and runs its own connect) holds the station, never begin() while
// associated (it erases the core's config first, an NVS write) -- an
// association that has had no address for AR_WIFI_REJOIN_ASSOC_CEIL_MS gets
// WRJ_RECONNECT instead (round 2) -- and otherwise on a capped backoff (logic/backoff) that starts at
// the drop: AR_WIFI_REJOIN_FIRST_MS, doubling to AR_WIFI_REJOIN_CAP_MS,
// forgotten on connect. A hold restarts the wait at the first step, so an
// owner that just resumed the network is not overtaken by an attempt that
// had come due behind it.
//
// The decision is time-based on purpose, not "the core has gone quiet": the
// cause above is the likely one, not a measured one, and a rejoin that waited
// for the core to stop retrying would depend on it being right.
//
// Plain C++17: no Arduino, FreeRTOS or LVGL. Times are millis() values and
// every comparison is wrap-safe.
#pragma once
#include <stdint.h>
#include "backoff.h"

// What the station looks like this loop pass, read in loop context.
struct WifiRejoinIn {
  bool ssidStored;   // a network is stored (g_set.wifiSsid is not empty)
  bool linkUp;       // WL_CONNECTED: associated AND holding an address
  bool associated;   // associated with an AP, address or not (DHCP pending,
                     //  lease lost): the core is still working on it
  bool ownerBusy;    // another owner holds the station: the Wi-Fi screen,
                     //  including the first run's Wi-Fi step
};

struct WifiRejoin {
  Backoff  bo;               // the wait before the next app attempt
  uint32_t downSince;        // when the link was last seen going down
  uint32_t attempts;         // app attempts since boot (/metrics)
  uint32_t outageAttempts;   // app attempts in the current (or last) outage
  uint32_t lastOutageMs;     // how long the last outage lasted, set on WRJ_UP
  uint32_t assocSince;       // start of the current unbroken association
                             //  without an address (valid while inAssoc)
  bool     down;             // the link was down at the last poll
  bool     inAssoc;          // associated, no address, no hold, last poll
  bool     ssidSeen;         // a network was stored at some point of this
                             //  outage: a first provisioning is no outage
};

// What loop() must do. A poll may return several; WRJ_BEGIN is the only
// action, the other two are for the serial log.
enum : uint8_t {
  WRJ_NONE  = 0,
  WRJ_DOWN  = 1u << 0,   // the link went down this poll
  WRJ_UP    = 1u << 1,   // the link came back this poll, after being down
  WRJ_BEGIN = 1u << 2,   // rejoin now, unassociated: the stored network
                         //  (net/wifi_link: esp_wifi_connect() alone when
                         //  the core already holds it, else begin())
  WRJ_RECONNECT = 1u << 3,   // associated with no address past the ceiling
                             //  (AR_WIFI_REJOIN_ASSOC_CEIL_MS): WiFi.reconnect(),
                             //  which writes no config. Never begin() here.
                             //  It ends the association, here and not when a
                             //  pass sees the drop, and the next one starts
                             //  its own ceiling: one per association.
};

// After the boot's own connect. `linkUp` false starts the wait from `now`,
// exactly as a drop would: the boot's begin() was the first attempt.
void wifiRejoinInit(WifiRejoin* r, uint32_t now, bool linkUp);
// Every loop pass.
uint8_t wifiRejoinPoll(WifiRejoin* r, uint32_t now, const WifiRejoinIn& in);
// For the log: ms until the next attempt may run, 0 when none is pending.
uint32_t wifiRejoinNextInMs(const WifiRejoin* r, uint32_t now);
// Does the core's station config already hold the stored network?
// `ssid` and `pass` are wifi_config_t's sta.ssid[32] and sta.password[64]:
// NUL-terminated only when shorter than the field. False for an empty or
// null stored SSID. Round 2 (security MEDIUM-2): when true, the rejoin needs
// no esp_wifi_set_config() and so no NVS write.
bool wifiCoreConfigMatches(const uint8_t ssid[32], const uint8_t pass[64],
                           const char* storedSsid, const char* storedPass);
// For the log: ms the link has been down, 0 while it is up (the length of
// the outage that just ended is `lastOutageMs`).
uint32_t wifiRejoinOfflineMs(const WifiRejoin* r, uint32_t now);
