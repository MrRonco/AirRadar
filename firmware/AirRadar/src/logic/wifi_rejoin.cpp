// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rejoin.cpp — see wifi_rejoin.h.
#include "wifi_rejoin.h"
#include "../config.h"

static_assert(AR_WIFI_REJOIN_FIRST_MS > 0, "the first wait must be positive");
static_assert(AR_WIFI_REJOIN_CAP_MS >= AR_WIFI_REJOIN_FIRST_MS, "cap below the first wait");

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

uint8_t wifiRejoinPoll(WifiRejoin* r, uint32_t now, const WifiRejoinIn& in) {
  if (in.linkUp) {
    backoffReset(r->bo);
    if (!r->down) return WRJ_NONE;
    r->down = false;
    r->lastOutageMs = now - r->downSince;
    return WRJ_UP;
  }
  uint8_t ev = WRJ_NONE;
  if (!r->down) {
    r->down = true;
    r->downSince = now;
    r->outageAttempts = 0;
    arm(r, now);
    ev = WRJ_DOWN;
  }
  // Someone else's turn: no network to join, the core still associated, or
  // the Wi-Fi screen holding the station. Each restarts the wait.
  if (!in.ssidStored || in.associated || in.ownerBusy) {
    arm(r, now);
    return ev;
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

bool wifiCoreConfigMatches(const uint8_t*, const uint8_t*, const char*, const char*) {
  return false;   // round 2 RED stub
}
