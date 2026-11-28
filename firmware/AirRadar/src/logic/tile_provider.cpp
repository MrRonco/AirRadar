// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_provider.cpp — see tile_provider.h.
#include "tile_provider.h"
#include <stdio.h>
#include <string.h>

namespace {
const int kZoomMax = 30;   // 2^30 still fits an int; no slippy server goes near it

// Append s to out[*len], keeping room for the NUL. False if it does not fit.
bool append(char* out, size_t cap, size_t* len, const char* s, size_t n) {
  if (n >= cap - *len) return false;
  memcpy(out + *len, s, n);
  *len += n;
  out[*len] = '\0';
  return true;
}

bool appendInt(char* out, size_t cap, size_t* len, int v) {
  char d[12];
  const int n = snprintf(d, sizeof(d), "%d", v);
  return n > 0 && append(out, cap, len, d, (size_t)n);
}

uint8_t clampLuma(long long v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
}  // namespace

bool tileUrlFormat(char* out, size_t cap, const char* host, const char* tmpl, int z, int x,
                   int y) {
  if (!out || cap == 0) return false;
  out[0] = '\0';
  if (!host || !tmpl || z < 0 || z > kZoomMax) return false;
  const long long n = 1LL << z;
  if (x < 0 || y < 0 || x >= n || y >= n) return false;
  size_t len = 0;
  bool ok = append(out, cap, &len, "https://", 8) && append(out, cap, &len, host, strlen(host));
  for (const char* p = tmpl; ok && *p; p++) {
    if (*p == '}') { ok = false; break; }
    if (*p != '{') { ok = append(out, cap, &len, p, 1); continue; }
    if (p[1] == '\0' || p[2] != '}') { ok = false; break; }
    switch (p[1]) {
      case 'z': ok = appendInt(out, cap, &len, z); break;
      case 'x': ok = appendInt(out, cap, &len, x); break;
      case 'y': ok = appendInt(out, cap, &len, y); break;
      default:  ok = false; break;
    }
    p += 2;
  }
  if (!ok) out[0] = '\0';
  return ok;
}

uint8_t tileToneApply(const TileTone& t, int lum) {
  const long long l = clampLuma(lum);
  if (t.den == 0) return (uint8_t)l;
  // 64-bit, so no configured constant can overflow; C division truncates
  // toward zero, which the preview tool reproduces.
  return clampLuma((long long)t.base + ((long long)t.pivot - l) * t.num / t.den);
}

void tileToneLut(const TileTone& t, uint8_t lut[256]) {
  for (int l = 0; l < 256; l++) lut[l] = tileToneApply(t, l);
}

uint8_t swap565Luma(uint16_t px) {
  const uint16_t c = (uint16_t)((px >> 8) | (px << 8));
  const int r8 = ((c >> 11) & 0x1F) << 3;
  const int g8 = ((c >> 5) & 0x3F) << 2;
  const int b8 = (c & 0x1F) << 3;
  return (uint8_t)((r8 * 77 + g8 * 150 + b8 * 29) >> 8);
}

TileBody tileBodySniff(const uint8_t* body, size_t len) {
  static const uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (!body) return TILEB_OTHER;
  if (len >= 3 && body[0] == 0xFF && body[1] == 0xD8 && body[2] == 0xFF) return TILEB_JPEG;
  if (len >= sizeof(kPng) && memcmp(body, kPng, sizeof(kPng)) == 0) return TILEB_PNG;
  return TILEB_OTHER;
}

const char* tileBodyName(TileBody b) {
  switch (b) {
    case TILEB_JPEG:  return "jpeg";
    case TILEB_PNG:   return "png";
    case TILEB_OTHER: return "other";
  }
  return "?";
}

