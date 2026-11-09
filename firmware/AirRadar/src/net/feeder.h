// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feeder.h — aircraft data acquisition (local feeder first, cloud fallback)
// Spawns short-lived tasks on core 0; results land in g_pending* (state.h).
#pragma once
#include "../core/state.h"

// Call from loop(): kicks a fetch task when due (local vs cloud cadence),
// respecting g_fetchInProgress. Also schedules the stats.json poll piggyback.
void feederLoop(uint32_t nowMs);

// Force an immediate fetch on next loop pass (after settings changes).
void feederKick();

// Derive the short display name for the local source from g_set.feedUrl host
// (an IPv4 literal or *.local host -> "LOCAL"; a named host -> first DNS label
// uppercased, e.g. "myfeeder.lan" -> "MYFEEDER").
// Writes into g_localSrcName. Call at boot and when feedUrl changes.
void feederUpdateSrcName();

// Feed bodies that arrived (HTTP 200) but could not be used, since boot, and
// the reason for the last one: "element_too_big", "truncated",
// "no_aircraft_array", ... ("ok" if none yet). A failing LOCAL body is never
// retried against the cloud (C7: the cloud query carries the home position),
// so this is how the owner can tell "feed too large" from "feeder down".
// For /metrics (WP-A). Safe from loop context.
uint32_t feederParseFailures();
const char* feederLastParseError();

// Cloud fallback attempts that failed, since boot, and why the last one did:
// "transport", "http_status", "framing_refused", "body_framing",
// "body_budget" or "parse" ("none" if none yet). Counted in exactly one
// place (logic/cloud_gate). Cloud parse failures are counted here and NOT in
// feederParseFailures(), which stays the local feeder's. Safe from loop
// context.
uint32_t feederCloudFailures();
const char* feederCloudLastFailure();
