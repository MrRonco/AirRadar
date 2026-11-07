// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_url.h — the cloud fallback's point query, as plain data and arithmetic.
//
// The fallback asks AR_CLOUD_API for the aircraft within a radius of home.
// adsb.lol (and airplanes.live before it, until it began answering every
// keyless request with 403) takes base + "lat/lon/radiusNM": readsb's
// /v2/point dialect, whose reply carries an "ac" array (logic/json_walk).
// The provider is one constant in config.h, so a swap is one edit there.
#pragma once
#include <stddef.h>

// The URL buffer net/feeder fetches with. The configured API must fit it at
// the longest coordinates and the radius cap (tests/host/test_cloud_url).
static const size_t kCloudUrlBytes = 128;

// The radius in whole nautical miles that covers rangeKm: rounded UP so no
// aircraft inside the scope's range falls outside the query, at least 1, and
// at most capNm. A non-finite or non-positive range gives 1.
int cloudRadiusNm(float rangeKm, int capNm);

// base + "%.4f/%.4f/%d" (lat, lon, cloudRadiusNm(rangeKm, capNm)).
// False (and out = "") when the result would not fit in cap, or lat/lon is
// not a finite point on the globe. A false here means do not fetch.
bool cloudPointUrl(char* out, size_t cap, const char* base, double lat, double lon,
                   float rangeKm, int capNm);
