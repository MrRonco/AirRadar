// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cache_rec.cpp — see cache_rec.h.
//
// Map trailer, little-endian:
//   0  "ARMP"   magic
//   4  u32      recipe (AR_MAP_RECIPE)
//   8  i32      range km
//  12  i32      lat, microdegrees
//  16  i32      lon, microdegrees
//  20  u32      CRC-32 of bytes 0..19
#include "cache_rec.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "geo.h"

static const uint8_t kMapMagic[4] = {'A', 'R', 'M', 'P'};
static const double  kMicro       = 1e6;
static const size_t  kMapCrcOff   = 20;

static void putLe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t getLe32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t micro(double deg) {
  return (uint32_t)(int32_t)lround(deg * kMicro);   // |deg| <= 180 fits easily
}

void mapTrailerEncode(uint8_t out[kMapTrailerBytes], uint32_t recipe, int rangeKm,
                      double lat, double lon) {
  memcpy(out, kMapMagic, sizeof(kMapMagic));
  putLe32(out + 4, recipe);
  putLe32(out + 8, (uint32_t)rangeKm);
  putLe32(out + 12, micro(lat));
  putLe32(out + 16, micro(lon));
  putLe32(out + kMapCrcOff, crc32Update(0, out, kMapCrcOff));
}

bool mapTrailerMatches(const uint8_t in[kMapTrailerBytes], uint32_t recipe, int rangeKm,
                       double lat, double lon) {
  uint8_t want[kMapTrailerBytes];
  mapTrailerEncode(want, recipe, rangeKm, lat, lon);
  return getLe32(in + kMapCrcOff) == crc32Update(0, in, kMapCrcOff) &&
         memcmp(in, want, kMapTrailerBytes) == 0;
}

// ---- R2-C1: the key says where, the trailer says what ----

// One strict decimal ("-12.345678"): sign, digits, at most one point, at
// least one digit. Rule 30: walk every character -- strtod alone would take
// "12.0x" as 12 and "nan" as a number.
static const char* parseDecimal(const char* p, double* out) {
  const char* start = p;
  if (*p == '-' || *p == '+') p++;
  int digits = 0, points = 0;
  for (; *p && *p != ','; p++) {
    if (*p >= '0' && *p <= '9') digits++;
    else if (*p == '.' && ++points == 1) {}
    else return nullptr;
  }
  if (digits == 0) return nullptr;
  char buf[24];
  const size_t n = (size_t)(p - start);
  if (n >= sizeof(buf)) return nullptr;
  memcpy(buf, start, n);
  buf[n] = 0;
  *out = strtod(buf, nullptr);
  return p;
}

bool mapKeyParse(const char* text, MapKey* out) {
  if (!text || !out) return false;
  MapKey k = {0, 0, 0};
  const char* p = parseDecimal(text, &k.lat);
  if (!p || *p != ',') return false;
  p = parseDecimal(p + 1, &k.lon);
  if (!p) return false;
  if (*p == ',') {
    p++;
    if (*p++ != 'r' || !*p) return false;
    uint32_t r = 0;
    for (; *p; p++) {
      if (*p < '0' || *p > '9' || r > 100000) return false;
      r = r * 10 + (uint32_t)(*p - '0');
    }
    k.recipe = r;
  }
  if (!geoLatLonValid(k.lat, k.lon)) return false;
  *out = k;
  return true;
}

void mapKeyFormat(char* out, size_t cap, double lat, double lon, uint32_t recipe) {
  snprintf(out, cap, "%.6f,%.6f,r%u", lat, lon, (unsigned)recipe);
}

// The most "%.6f" can move a value is half a microdegree; the 1e-9 absorbs
// the parse's last-bit error so an exact half still matches.
static const double kMapKeyTolDeg = 5.0e-7 + 1e-9;

// Same place at the key's own precision (R3-C1). Not micro() == micro():
// "%.6f" rounds the exact binary value, lround() rounds the product half away
// from zero, and for a home with a seventh decimal of 5 the two disagree by a
// microdegree -- ~9.6% of pasted 7-decimal homes "moved" at every boot and
// wiped the cache. A tolerance of what the printing can do cannot disagree.
static bool sameHome(const MapKey& k, double lat, double lon) {
  return fabs(k.lat - lat) <= kMapKeyTolDeg && fabs(k.lon - lon) <= kMapKeyTolDeg;
}

MapKeyPlan mapKeyBootPlan(const char* keyText, double homeLat, double homeLon) {
  MapKey k;
  return mapKeyParse(keyText, &k) && sameHome(k, homeLat, homeLon) ? MAPKEY_KEEP
                                                                   : MAPKEY_REKEY;
}

bool mapKeyAllowsLegacy(const char* keyText, double homeLat, double homeLon) {
  MapKey k;
  return mapKeyParse(keyText, &k) && sameHome(k, homeLat, homeLon) &&
         k.recipe < kMapFirstTrailerRecipe;
}

MapCacheUse mapCacheClassify(size_t fileSize, size_t pixelBytes, const uint8_t* trailer,
                             uint32_t recipe, int rangeKm, double lat, double lon,
                             bool legacyAllowed) {
  if (fileSize == pixelBytes + kMapTrailerBytes) {
    if (!trailer) return MAPC_REJECT;
    if (mapTrailerMatches(trailer, recipe, rangeKm, lat, lon)) return MAPC_USE;
    // An intact trailer from an OLDER recipe that proves this range and place:
    // the style is stale, the map is not foreign. Kept like a v7.2.x file.
    // The recipe is re-encoded into the comparison, so the CRC and every
    // other field must still match exactly.
    const uint32_t old = getLe32(trailer + 4);
    if (old >= kMapFirstTrailerRecipe && old < recipe &&
        mapTrailerMatches(trailer, old, rangeKm, lat, lon))
      return MAPC_USE_LEGACY;
    return MAPC_REJECT;
  }
  // Exactly the pixels and nothing after them is the v7.2.x shape. The
  // range it shows is unproven (the C2 race could have written another
  // range's pixels), which the owner accepted over showing no map at all.
  if (fileSize == pixelBytes && legacyAllowed) return MAPC_USE_LEGACY;
  return MAPC_REJECT;
}
