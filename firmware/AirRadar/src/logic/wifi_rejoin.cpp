// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rejoin.cpp — see wifi_rejoin.h. RED stub: RC6's behaviour, no app rejoin.
#include "wifi_rejoin.h"
#include "../config.h"

void wifiRejoinInit(WifiRejoin* r, uint32_t, bool linkUp) {
  *r = WifiRejoin{};
  backoffInit(r->bo, AR_WIFI_REJOIN_FIRST_MS, AR_WIFI_REJOIN_CAP_MS);
  r->down = !linkUp;
}
uint8_t wifiRejoinPoll(WifiRejoin*, uint32_t, const WifiRejoinIn&) { return WRJ_NONE; }
uint32_t wifiRejoinNextInMs(const WifiRejoin*, uint32_t) { return 0; }
uint32_t wifiRejoinOfflineMs(const WifiRejoin*, uint32_t) { return 0; }
