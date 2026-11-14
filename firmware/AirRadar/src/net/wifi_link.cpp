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
#include <esp_wifi.h>
#include <strings.h>    // explicit_bzero (newlib)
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

// The static-IP config the boot applied (code review LOW-1, round 2). A
// static-IP edit on the panel writes g_set.net* and asks for a reboot; a
// rejoin must not apply it live, so the begin() fallback re-applies this
// snapshot and never g_set. The connect paths re-apply nothing: the netif
// keeps its static config across a disconnect.
struct StaticSnap { bool on; IPAddress ip, gw, mk, dn; };
static StaticSnap            s_bootStatic = {false, {}, {}, {}, {}};
static bool                  s_bootStaticTaken = false;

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
  if (!s_bootStaticTaken) s_bootStatic = {true, ip, gw, mk, dn};
}

void wifiBeginStored() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  applyStaticIpIfSet();
  s_bootStaticTaken = true;            // the first call is the boot's
  WiFi.begin(g_set.wifiSsid.c_str(), g_set.wifiPass.c_str());
}

// The begin() fallback of a rejoin: the boot's static config, not g_set's.
static void beginStoredWithBootStatic() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  if (s_bootStatic.on)
    WiFi.config(s_bootStatic.ip, s_bootStatic.gw, s_bootStatic.mk, s_bootStatic.dn);
  WiFi.begin(g_set.wifiSsid.c_str(), g_set.wifiPass.c_str());
}

// Security MEDIUM-2 (round 2). WiFi.begin() always calls
// esp_wifi_set_config(), and with WiFi.persistent on (the core's default)
// that may be an NVS write: a whole-screen shake (rule 22) on every attempt
// of an outage. When the core already holds the stored network -- it does
// after the boot's begin(), the Wi-Fi screen's RESUME or a commit -- the
// rejoin needs only esp_wifi_connect(): WiFi.reconnect() (STA.cpp:572-577)
// writes no config, re-applies no static IP and erases nothing. begin()
// stays as the fallback for a core holding something else, where a config
// write is the point. The SSID and passphrase are compared, never printed.
static const char* rejoinUnassociated() {
  WiFi.setAutoReconnect(true);          // a flag in STAClass, no driver call
  wifi_config_t cur;
  const bool have = esp_wifi_get_config(WIFI_IF_STA, &cur) == ESP_OK &&
                    wifiCoreConfigMatches(cur.sta.ssid, cur.sta.password,
                                          g_set.wifiSsid.c_str(), g_set.wifiPass.c_str());
  // The passphrase does not linger on the stack. A memset() of a local that
  // is never read again is a dead store the compiler may drop (code LOW-A);
  // explicit_bzero() is newlib's out-of-line wipe, which it may not.
  explicit_bzero(&cur, sizeof(cur));
  if (have) return WiFi.reconnect() ? "connect" : "connect (refused)";
  // Security LOW-1: associated since the decision? begin() would erase the
  // config first (STA.cpp:381). Narrows the window; the connect path above
  // has none.
  if (WiFi.STA.connected()) return "nothing (associated meanwhile)";
  beginStoredWithBootStatic();
  return "begin";
}

// Associated with no address past the ceiling: drop the association and
// start a fresh one, with no config write (WiFi.reconnect()).
static const char* rejoinAssociated() {
  WiFi.setAutoReconnect(true);
  return WiFi.reconnect() ? "reassociate" : "reassociate (refused)";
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

// A reassociate ends the association in the logic (round 4), so the next
// one, or the one still standing after a refused reconnect, starts its own
// ceiling: the backoff's "next in" would not be the next attempt, so that
// line names the ceiling instead (HIL 30 (d) reads it). Chosen by the
// action, not by comparing the returned string (round 4, security INFO).
static void printAttempt(uint32_t nowMs, const char* via, bool reassociate) {
  const unsigned long n = s_rj.attempts;
  const unsigned long off = wifiRejoinOfflineMs(&s_rj, nowMs) / 1000;
  if (reassociate)
    Serial.printf("[net] rejoin attempt #%lu after %lu s offline via %s - next %lu s after it reassociates\n",
                  n, off, via, (unsigned long)(AR_WIFI_REJOIN_ASSOC_CEIL_MS / 1000));
  else
    Serial.printf("[net] rejoin attempt #%lu after %lu s offline via %s - next in %lu s\n",
                  n, off, via, (unsigned long)(wifiRejoinNextInMs(&s_rj, nowMs) / 1000));
}

void wifiLinkLoop(uint32_t nowMs, bool stationOwned) {
  printDisconnects();
  if (!s_armed) return;
  const WifiRejoinIn in = {g_set.wifiSsid.length() > 0, WiFi.status() == WL_CONNECTED,
                           WiFi.STA.connected(), stationOwned};
  const uint8_t a = wifiRejoinPoll(&s_rj, nowMs, in);
  if (a & WRJ_DOWN)                     // reported only with a network stored
    Serial.printf("[net] link down - app rejoin in %lu s unless the core reconnects first\n",
                  (unsigned long)(wifiRejoinNextInMs(&s_rj, nowMs) / 1000));
  if (a & WRJ_UP)
    Serial.printf("[net] link back after %lu s offline (%lu app rejoin attempt(s))\n",
                  (unsigned long)(s_rj.lastOutageMs / 1000), (unsigned long)s_rj.outageAttempts);
  if (a & (WRJ_BEGIN | WRJ_RECONNECT)) {
    s_rejoins.fetch_add(1, std::memory_order_relaxed);
    const bool reassociate = (a & WRJ_RECONNECT) != 0;
    printAttempt(nowMs, reassociate ? rejoinAssociated() : rejoinUnassociated(), reassociate);
  }
}

uint32_t wifiDisconnects() { return s_discHead.load(std::memory_order_relaxed); }
uint8_t wifiLastDisconnectReason() { return s_discLast.load(std::memory_order_relaxed); }
uint32_t wifiRejoinAttempts() { return s_rejoins.load(std::memory_order_relaxed); }
