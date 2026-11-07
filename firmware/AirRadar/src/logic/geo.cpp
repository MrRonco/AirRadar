// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// geo.cpp — see geo.h. Written as positive range tests on purpose: every
// comparison with NaN is false, so "inside" can only be proven, never assumed.
#include "geo.h"

bool geoLatLonValid(double lat, double lon) {
  return lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

bool geoWithinRange(float distKm, float rangeKm) {
  return distKm >= 0.0f && distKm <= rangeKm;
}
