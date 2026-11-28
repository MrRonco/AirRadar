// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_url.cpp — see cloud_url.h.
#include "cloud_url.h"

#include <math.h>
#include <stdio.h>

#include "../config.h"

int cloudRadiusNm(float rangeKm, int capNm) {
  if (capNm < 1) capNm = 1;
  if (isnan(rangeKm) || rangeKm <= 0.0f) return 1;
  const float nm = ceilf(rangeKm / AR_KM_PER_NM);
  if (!(nm < (float)capNm)) return capNm;      // also +inf
  return nm < 1.0f ? 1 : (int)nm;
}

bool cloudPointUrl(char* out, size_t cap, const char* base, double lat, double lon,
                   float rangeKm, int capNm) {
  if (!out || cap == 0) return false;
  out[0] = '\0';
  if (!base) return false;
  if (!isfinite(lat) || !isfinite(lon) || fabs(lat) > 90.0 || fabs(lon) > 180.0) return false;
  const int n = snprintf(out, cap, "%s%.4f/%.4f/%d", base, lat, lon,
                         cloudRadiusNm(rangeKm, capNm));
  if (n < 0 || (size_t)n >= cap) {
    out[0] = '\0';
    return false;
  }
  return true;
}
