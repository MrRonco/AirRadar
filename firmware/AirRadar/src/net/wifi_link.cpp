// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_link.cpp — see wifi_link.h and CLAUDE.md rule 43.
//
// The disconnect callback runs in the Network library's event task
// ("arduino_events"), not in loop(). It only stores: the reason into a small
// single-producer ring and the counters into atomics. loop() prints one line
// per event, so the 15 s blocking connect at boot loses nothing up to
// AR_WIFI_DISC_LOG_SLOTS events, and says how many it lost beyond that. The
// reason names are the core's own (STAClass::disconnectReasonName), looked
// up in loop context. The event's SSID is never read: nothing here may print
// a network name.
#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include "../config.h"
#include "../core/state.h"
#include "../logic/wifi_rejoin.h"
#include "wifi_link.h"

static_assert((AR_WIFI_DISC_LOG_SLOTS & (AR_WIFI_DISC_LOG_SLOTS - 1)) == 0,
              "AR_WIFI_DISC_LOG_SLOTS must be a power of two");

static std::atomic<uint32_t> s_discHead{0};      // events since boot (producer)
static std::atomic<uint8_t>  s_discLast{0};
static std::atomic<uint32_t> s_rejoins{0};
static uint8_t               s_discRing[AR_WIFI_DISC_LOG_SLOTS];
static uint32_t              s_discTail = 0;     // loop's read position
static WifiRejoin            s_rj;
static bool                  s_armed = false;

// Network event task. Store only.
static void onStaDisconnected(arduino_event_t* ev) {
  uint8_t reason = ev ? ev->event_info.wifi_sta_disconnected.reason : 0;
  if (!reason) reason = WIFI_REASON_UNSPECIFIED;   // as the core does (STA.cpp:142)
  const uint32_t h = s_discHead.load(std::memory_order_relaxed);
  s_discRing[h & (AR_WIFI_DISC_LOG_SLOTS - 1)] = reason;
  s_discLast.store(reason, std::memory_order_relaxed);
  s_discHead.store(h + 1, std::memory_order_release);
}

void wifiLinkHook() {
  WiFi.onEvent(onStaDisconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

void applyStaticIpIfSet() {
  if (!g_set.netStatic) return;
  IPAddress ip, gw, mk, dn;
  if (!ip.fromString(g_set.netIp) || !gw.fromString(g_set.netGw) ||
      !mk.fromString(g_set.netMask)) {
    Serial.println("[net] static config invalid - falling back to DHCP");
    return;
  }
  if (!g_set.netDns.length() || !dn.fromString(g_set.netDns)) dn = gw;
  WiFi.config(ip, gw, mk, dn);
}

void wifiBeginStored() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  applyStaticIpIfSet();
  WiFi.begin(g_set.wifiSsid.c_str(), g_set.wifiPass.c_str());
}

void wifiLinkArm(uint32_t nowMs, bool linkUp) {
  wifiRejoinInit(&s_rj, nowMs, linkUp);
  s_armed = true;
}

// One line per event since the last pass, oldest first.
static void printDisconnects() {
  const uint32_t head = s_discHead.load(std::memory_order_acquire);
  if (head - s_discTail > AR_WIFI_DISC_LOG_SLOTS) {
    Serial.printf("[net] %lu disconnect event(s) not logged (more than %d between loop passes)\n",
                  (unsigned long)(head - s_discTail - AR_WIFI_DISC_LOG_SLOTS),
                  (int)AR_WIFI_DISC_LOG_SLOTS);
    s_discTail = head - AR_WIFI_DISC_LOG_SLOTS;
  }
  for (; s_discTail != head; s_discTail++) {
    const uint8_t r = s_discRing[s_discTail & (AR_WIFI_DISC_LOG_SLOTS - 1)];
    Serial.printf("[net] disconnected (reason %u %s)\n", (unsigned)r,
                  WiFi.STA.disconnectReasonName((wifi_err_reason_t)r));
  }
}

void wifiLinkLoop(uint32_t nowMs, bool stationOwned) {
  printDisconnects();
  if (!s_armed) return;
  const WifiRejoinIn in = {g_set.wifiSsid.length() > 0, WiFi.status() == WL_CONNECTED,
                           WiFi.STA.connected(), stationOwned};
  const uint8_t a = wifiRejoinPoll(&s_rj, nowMs, in);
  if (a & WRJ_DOWN)
    Serial.printf("[net] link down - app rejoin in %lu s unless the core reconnects first\n",
                  (unsigned long)(wifiRejoinNextInMs(&s_rj, nowMs) / 1000));
  if (a & WRJ_UP)
    Serial.printf("[net] link back after %lu s offline (%lu app rejoin attempt(s))\n",
                  (unsigned long)(s_rj.lastOutageMs / 1000), (unsigned long)s_rj.outageAttempts);
  if (a & WRJ_BEGIN) {
    s_rejoins.fetch_add(1, std::memory_order_relaxed);
    wifiBeginStored();
    Serial.printf("[net] rejoin attempt #%lu after %lu s offline - next in %lu s\n",
                  (unsigned long)s_rj.attempts,
                  (unsigned long)(wifiRejoinOfflineMs(&s_rj, nowMs) / 1000),
                  (unsigned long)(wifiRejoinNextInMs(&s_rj, nowMs) / 1000));
  }
}

uint32_t wifiDisconnects() { return s_discHead.load(std::memory_order_relaxed); }
uint8_t wifiLastDisconnectReason() { return s_discLast.load(std::memory_order_relaxed); }
uint32_t wifiRejoinAttempts() { return s_rejoins.load(std::memory_order_relaxed); }
