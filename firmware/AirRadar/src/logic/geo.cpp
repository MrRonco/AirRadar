// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// geo.cpp — see geo.h. Written as positive range tests on purpose: every
// comparison with NaN is false, so "inside" can only be proven, never assumed.
#include "geo.h"
#include <math.h>

static inline double d2r(double d) { return d * M_PI / 180.0; }

bool geoLatLonValid(double lat, double lon) {
  return lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

bool geoWithinRange(float distKm, float rangeKm) {
  return distKm >= 0.0f && distKm <= rangeKm;
}

float geoDistanceKm(double la1, double lo1, double la2, double lo2) {
  const double dLa = d2r(la2 - la1), dLo = d2r(lo2 - lo1);
  const double a = sin(dLa / 2) * sin(dLa / 2) +
                   cos(d2r(la1)) * cos(d2r(la2)) * sin(dLo / 2) * sin(dLo / 2);
  return (float)(6371.0 * 2 * atan2(sqrt(a), sqrt(1 - a)));
}
