// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// track_evict.cpp — see track_evict.h.
#include "track_evict.h"
#include <math.h>

static float farKey(float d) { return isfinite(d) ? d : INFINITY; }

// Is a a better victim than b? Staler first, then farther.
static bool worse(const EvictCand& a, const EvictCand& b) {
  if (a.ageMs != b.ageMs) return a.ageMs > b.ageMs;
  return farKey(a.distKm) > farKey(b.distKm);
}

int trackEvictPick(const EvictCand* c, int n) {
  if (!c || n <= 0) return -1;
  for (int i = 0; i < n; i++)
    if (!c[i].valid) return i;
  int pick = -1, selected = -1;
  for (int i = 0; i < n; i++) {
    if (c[i].inBatch) continue;
    if (c[i].selected) { selected = i; continue; }
    if (pick < 0 || worse(c[i], c[pick])) pick = i;
  }
  return pick >= 0 ? pick : selected;
}
