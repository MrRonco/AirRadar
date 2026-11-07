// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web_policy.h — what the web console may do, decided in one place.
//
// With no Web & API password set (the default after every first install) any
// LAN client could flash firmware, forget the Wi-Fi or rewrite the network
// (review S1). The owner chose to REFUSE the routes and fields that change
// where the device connects, what it runs or who can log in until a password
// exists -- and the first password can only be set on the touchscreen, so a
// LAN attacker cannot set one and lock the owner out.
//
// Plain C++17, no Arduino types.
#pragma once
#include <stdint.h>

enum WebRoute {
  WR_ROOT, WR_SAVE, WR_WIFI, WR_NET, WR_FORGET, WR_INTEGRATIONS, WR_UPDATE,
  WR_API_STATE, WR_API_CONFIG_GET, WR_API_CONFIG_POST, WR_API_SELECT,
  WR_API_PROBE, WR_SCREEN, WR_METRICS, WR_STALLS, WR_HEAPWALK, WR_NOT_FOUND,
};

enum WebDecision { WEB_ALLOW, WEB_DENY_NO_PASSWORD };

WebDecision webRoutePolicy(WebRoute r, bool passwordSet);
// One POST /api/config field (exact name, ASCII case-insensitive).
WebDecision webFieldPolicy(const char* field, bool passwordSet);
// /update reboots only when this request began an update and committed it.
bool webUpdateShouldReboot(bool began, bool committed);
