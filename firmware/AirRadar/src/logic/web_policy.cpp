// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// web_policy.cpp — see web_policy.h.
#include "web_policy.h"
#include <string.h>
#include <strings.h>
#include <cmath>

WebDecision webRoutePolicy(WebRoute r, bool passwordSet) {
  if (passwordSet) return WEB_ALLOW;
  switch (r) {
    case WR_UPDATE:         // what it runs
    case WR_FORGET:         // where it connects
    case WR_WIFI:
    case WR_NET:
    case WR_INTEGRATIONS:   // broker, and the password itself
    // Not in the original list, refused for the same reason: /api/probe makes
    // the DEVICE fetch an arbitrary URL, which reaches networks the caller
    // may not (review S5), and /api/heapwalk dumps raw heap (S6).
    case WR_API_PROBE:
    case WR_HEAPWALK:
    // R2-S6: the panel mirror shows the map around home. It cannot be
    // redacted, so it is not served to an unauthenticated client.
    case WR_SCREEN:
    // R3-S3: with no aircraft list served, its 200-or-404 would still answer
    // "is this ICAO hex in range?" one guess at a time.
    case WR_API_SELECT:
      return WEB_DENY_NO_PASSWORD;
    default:
      return WEB_ALLOW;
  }
}

// Fields that change where the device connects or who can log in. "feed"
// joined in R2-S4 (owner decision): it makes the device fetch a URL of the
// caller's choosing every few seconds, which is /api/probe on a timer.
static const char* const kGuardedFields[] = {
    "ppass", "ssid", "pass", "nstat", "nip", "ngw", "nmask", "ndns", "mqtturi", "mqtten",
    "feed",
};

WebDecision webFieldPolicy(const char* field, bool passwordSet) {
  if (passwordSet || !field) return WEB_ALLOW;
  for (const char* g : kGuardedFields)
    if (!strcasecmp(field, g)) return WEB_DENY_NO_PASSWORD;
  return WEB_ALLOW;
}

bool webUpdateShouldReboot(bool began, bool committed) {
  return began && committed;
}

static bool eqi(const char* a, const char* b) { return a && !strcasecmp(a, b); }

bool webFetchAllowed(const char* site, const char* mode, const char* dest, bool isGet) {
  if (!site || !*site) return true;             // not a browser, or a very old one
  if (eqi(site, "same-origin") || eqi(site, "none")) return true;
  if (eqi(site, "cross-site") || eqi(site, "same-site"))
    return isGet && eqi(mode, "navigate") && eqi(dest, "document");
  return false;                                 // a value no browser sends
}

WebPrivacy webPrivacyFor(bool passwordSet) {
  return passwordSet ? WebPrivacy{true, true, true, true, true}
                     : WebPrivacy{false, false, false, false, false};
}

double webDistanceShown(double km, const WebPrivacy& p) {
  if (p.exactDistance || !std::isfinite(km)) return km;
  return std::round(km);           // 1 km steps: three of them no longer pin a house
}

// Every name apiCfgApply() reads (svc/web.cpp). Keep the two in step.
static const char* const kConfigApplied[] = {
    "lat", "lon", "rng", "feed", "lbl", "wxen", "units", "clk24", "issen",
    "logoen", "mapen", "tz", "mqtten", "mqtturi", "fcls", "faltlo", "falthi", "watch",
};

bool webConfigKeyApplies(const char* key) {
  if (!key) return false;
  for (const char* k : kConfigApplied)
    if (!strcmp(k, key)) return true;
  return false;
}
