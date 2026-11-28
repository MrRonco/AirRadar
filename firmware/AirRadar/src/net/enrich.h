// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// enrich.h — keyless enrichment lookups: weather (Open-Meteo), ISS
// (open-notify), route (adsbdb). Tasks on core 0; results into g_wx /
// g_iss (small structs written under g_dataMux) and g_routeRes* slot.
#pragma once
#include "../core/state.h"

// Call from loop(): schedules weather + ISS polls per config cadence and
// honours g_set.wxEn / g_set.issEn.
void enrichLoop(uint32_t nowMs);

// Request an adsbdb route lookup for the given hex/callsign (deduped: no-op
// while a lookup is in flight). Result appears in g_routeRes* with
// g_routeResReady=true; loop applies it via enrichApplyRoute().
// RREQ_DEFERRED: the two-task cap (rule 45) held the spawn. Nothing was
// asked and nothing is marked tried; ask again in AR_NET_DEFER_RETRY_MS.
enum RouteReq : uint8_t { RREQ_DONE, RREQ_DEFERRED };
RouteReq enrichRequestRoute(const char* hex, const char* flight);

// Background walk: one adsbdb lookup per AR_POLL_ROUTE_MS for a visible
// aircraft that has not been tried yet, nearest first. Without it only the
// SELECTED aircraft ever gets a route. Loop context.
void enrichRouteWalk(uint32_t nowMs);

// Route cache: a PSRAM table, RAM only (rule 22: no flash writes while the
// panel runs). Routes are static per callsign, so caching them makes
// origin/destination survive the TLS gate closing under heap pressure; a
// reboot starts it empty. Call once in setup.
void enrichRouteCacheBegin();

// Loop-context: if a route result is ready, write it into the matching track
// (marking routeTried) and return true so the UI can refresh.
bool enrichApplyRoute();

// Force an immediate weather refetch (after location change).
void enrichKickWeather();
