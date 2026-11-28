// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rejoin.cpp — see wifi_rejoin.h.
#include "wifi_rejoin.h"
#include "../config.h"
#include <string.h>

static_assert(AR_WIFI_REJOIN_FIRST_MS > 0, "the first wait must be positive");
static_assert(AR_WIFI_REJOIN_CAP_MS >= AR_WIFI_REJOIN_FIRST_MS, "cap below the first wait");
static_assert(AR_WIFI_REJOIN_ASSOC_CEIL_MS > 0, "the association ceiling must be positive");

// Start the wait from `now` at the first step. backoffFail() waits curMs
// (the first step, after a reset) and doubles it for the next attempt.
static void arm(WifiRejoin* r, uint32_t now) {
  backoffReset(r->bo);
  backoffFail(r->bo, now);
}

void wifiRejoinInit(WifiRejoin* r, uint32_t now, bool linkUp) {
  *r = WifiRejoin{};
  backoffInit(r->bo, AR_WIFI_REJOIN_FIRST_MS, AR_WIFI_REJOIN_CAP_MS);
  r->down = !linkUp;
  if (r->down) {
    r->downSince = now;
    arm(r, now);
  }
}

// The link is up: forget the backoff. An outage is reported as over only if
// a network was stored during it (a first provisioning is not an outage).
static uint8_t pollUp(WifiRejoin* r, uint32_t now) {
  backoffReset(r->bo);
  r->inAssoc = false;
  if (!r->down) return WRJ_NONE;
  r->down = false;
  r->lastOutageMs = now - r->downSince;
  return r->ssidSeen ? WRJ_UP : WRJ_NONE;
}

// Associated with no address. Below the ceiling the core is still working
// on it: hold. Past it, the non-erasing reconnect.
static uint8_t pollAssociated(WifiRejoin* r, uint32_t now) {
  if (!r->inAssoc) {
    r->inAssoc = true;
    r->assocSince = now;
    arm(r, now);
  }
  if ((uint32_t)(now - r->assocSince) < AR_WIFI_REJOIN_ASSOC_CEIL_MS) return WRJ_NONE;
  if (!backoffReady(r->bo, now)) return WRJ_NONE;
  r->attempts++;
  r->outageAttempts++;
  // WiFi.reconnect() ends this association (esp_wifi_disconnect() first),
  // so end it here rather than wait for a pass to see the drop, which a
  // long stall in one loop stage can hide (round 4, code NEW-LOW-2). The
  // next pass that sees "associated" starts a fresh ceiling; one that sees
  // the station unassociated gets the unassociated path 30 s from now.
  r->inAssoc = false;
  arm(r, now);
  return WRJ_RECONNECT;
}

uint8_t wifiRejoinPoll(WifiRejoin* r, uint32_t now, const WifiRejoinIn& in) {
  if (in.linkUp) return pollUp(r, now);
  uint8_t ev = WRJ_NONE;
  if (!r->down) {
    r->down = true;
    r->downSince = now;
    r->outageAttempts = 0;
    r->ssidSeen = false;
    arm(r, now);
    if (in.ssidStored) ev = WRJ_DOWN;
  }
  if (in.ssidStored) r->ssidSeen = true;
  // Someone else's turn: no network to join, or the Wi-Fi screen holding
  // the station. Each restarts the wait, and the association ceiling.
  if (!in.ssidStored || in.ownerBusy) {
    r->inAssoc = false;
    arm(r, now);
    return ev;
  }
  if (in.associated) return ev | pollAssociated(r, now);
  if (r->inAssoc) {                 // the association ended: wait afresh
    r->inAssoc = false;
    arm(r, now);
  }
  if (!backoffReady(r->bo, now)) return ev;
  backoffFail(r->bo, now);
  r->attempts++;
  r->outageAttempts++;
  return ev | WRJ_BEGIN;
}

uint32_t wifiRejoinNextInMs(const WifiRejoin* r, uint32_t now) {
  if (!r->down || backoffReady(r->bo, now)) return 0;
  return r->bo.untilMs - now;
}

uint32_t wifiRejoinOfflineMs(const WifiRejoin* r, uint32_t now) {
  return r->down ? now - r->downSince : 0;
}

// A field of `cap` bytes holds `want` when its first strlen(want) bytes are
// want's and, if that is shorter than the field, the next byte is NUL.
static bool fieldHolds(const uint8_t* field, size_t cap, const char* want) {
  const size_t n = strlen(want);
  if (n > cap) return false;
  if (memcmp(field, want, n) != 0) return false;
  return n == cap || field[n] == 0;
}

bool wifiCoreConfigMatches(const uint8_t ssid[32], const uint8_t pass[64],
                           const char* storedSsid, const char* storedPass) {
  if (!ssid || !pass || !storedSsid || !*storedSsid) return false;
  return fieldHolds(ssid, 32, storedSsid) && fieldHolds(pass, 64, storedPass ? storedPass : "");
}
