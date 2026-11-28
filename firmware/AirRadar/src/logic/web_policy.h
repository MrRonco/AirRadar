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
// A POST /api/config field that apiCfgApply acts on (exact name). A request
// with none of them changes nothing and is not counted as a write (R3-S6).
// Guarded names that apiCfgApply never reads (ssid, ppass, ...) are not
// here: webFieldPolicy refuses them first, or /integrations owns them.
bool webConfigKeyApplies(const char* key);
// /update reboots only when this request began an update and committed it.
bool webUpdateShouldReboot(bool began, bool committed);

// Fetch metadata, which the browser sets and page script cannot forge
// (review S5). same-origin, none (typed or bookmarked) and absent (curl,
// scripts) pass. cross-site is CSRF and same-site is a sibling host on the
// LAN, so both are refused -- except a top-level GET navigation to a
// document, which is how a link to the console opens it. Any of the three
// values may be null or empty when absent.
bool webFetchAllowed(const char* site, const char* mode, const char* dest, bool isGet);

// Home privacy (review R2-S6, owner decision 2026-11-07). While no password
// is set nobody is authenticated, and every LAN client could read the home
// position: outright as lat/lon, by trilateration from per-aircraft
// distances and the nearest aircraft's bearing, or as the map in
// /screen.bmp. Without a password the web serves no home lat/lon, distances
// rounded to whole km and no bearing, and /screen.bmp is refused
// (webRoutePolicy). With a password every route needs it, so whoever gets
// this far has supplied it and sees full precision. MQTT is not the web and
// is unaffected.
//
// R3-S3 (owner decision 2026-11-07) goes further: without a password the web
// serves no per-aircraft data at all -- no list, no nearest, no selected
// target, no /api/select -- because the in-range set with its positions puts
// home inside the receiver's range circle however the distances are
// rounded. Aggregate counts (/api/state, /metrics) stay.
//
// R4-S2: the same holds for /api/stalls' event list. A long pass's flush
// bounding box, when small, is a screen position relative to the scope's
// centre. Without a password the report keeps its per-stage counts only.
struct WebPrivacy {
  bool homeCoords;      // home lat/lon in JSON and in the console form
  bool exactDistance;   // false: dist_km rounded to whole kilometres
  bool bearing;         // nearest-aircraft bearing from home
  bool traffic;         // any per-aircraft data: list, nearest, selected (R3-S3)
  bool stallEvents;     // /api/stalls per-event list and flush boxes (R4-S2)
};
WebPrivacy webPrivacyFor(bool passwordSet);
double webDistanceShown(double km, const WebPrivacy& p);
