// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_sanitize.cpp — see feed_sanitize.h.
#include "feed_sanitize.h"
#include "text_valid.h"
#include <math.h>

static const float kFullCircleDeg = 360.0f;

static void findFar(NearestSet& s) {
  s.far = 0;
  for (int i = 1; i < s.n; i++)
    if (s.dist[i] > s.dist[s.far]) s.far = i;
}

void nearestInit(NearestSet& s, int cap) {
  s.cap = cap < 0 ? 0 : (cap > AR_MAX_TRACKS ? AR_MAX_TRACKS : cap);
  s.n = 0;
  s.far = 0;
}

int nearestOffer(NearestSet& s, float d) {
  // Refused before it can be stored: a stored NaN is what pinned s.far (C3).
  if (!(d >= 0.0f) || !isfinite(d)) return -1;
  if (s.n < s.cap) {
    const int slot = s.n++;
    s.dist[slot] = d;
    if (s.n == s.cap) findFar(s);
    return slot;
  }
  if (s.cap == 0 || !(d < s.dist[s.far])) return -1;
  const int slot = s.far;                 // closer than our worst: take its slot
  s.dist[slot] = d;
  findFar(s);
  return slot;
}

static int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int altOrUnknown(int ft) {
  return (ft < AR_FEED_ALT_MIN_FT || ft > AR_FEED_ALT_MAX_FT) ? -1 : ft;
}

ApiPlane feedClampNumbers(const ApiPlane& p) {
  ApiPlane c = p;
  c.gsKt = (isfinite(p.gsKt) && p.gsKt > 0.0f)
               ? (p.gsKt > (float)AR_FEED_GS_MAX_KT ? (float)AR_FEED_GS_MAX_KT : p.gsKt)
               : 0.0f;
  if (!isfinite(p.trackDeg)) {
    c.trackDeg = 0.0f;
  } else {
    float t = fmodf(p.trackDeg, kFullCircleDeg);
    if (t < 0.0f) t += kFullCircleDeg;
    c.trackDeg = (t >= kFullCircleDeg) ? 0.0f : t;   // -1e-9 + 360 rounds to 360
  }
  c.altFt    = altOrUnknown(p.altFt);
  c.navAltFt = (p.navAltFt < 0) ? -1 : altOrUnknown(p.navAltFt);
  c.vRateFpm = clampInt(p.vRateFpm, -AR_FEED_VRATE_MAX_FPM, AR_FEED_VRATE_MAX_FPM);
  return c;
}

ApiPlane feedCleanStrings(const ApiPlane& in) {
  ApiPlane p = in;
  if (!textHexClean(in.hex, p.hex)) p.hex[0] = '\0';
  textIdentClean(in.flight,   p.flight,   sizeof(p.flight));
  textIdentClean(in.reg,      p.reg,      sizeof(p.reg));
  textIdentClean(in.typeCode, p.typeCode, sizeof(p.typeCode));
  textIdentClean(in.category, p.category, sizeof(p.category));
  textSquawkClean(in.squawk,  p.squawk,   sizeof(p.squawk));
  textFreeClean(in.desc,      p.desc,     sizeof(p.desc));
  textFreeClean(in.ownOp,     p.ownOp,    sizeof(p.ownOp));
  textDigitsClean(in.year,    p.year,     sizeof(p.year));
  return p;
}
