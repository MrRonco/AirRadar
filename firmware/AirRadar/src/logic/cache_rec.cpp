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
#include <string.h>
#include "crc32.h"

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
