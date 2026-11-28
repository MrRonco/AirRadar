// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_provider.h — what a base-map provider is, as plain data and arithmetic.
//
// A provider is three things, all defined together in config.h so a swap is
// one edit there (plus an AR_MAP_RECIPE bump, rule 24):
//   - where a tile is: AR_TILE_HOST + AR_TILE_PATH, a template with {z} {x}
//     {y} (Esri's REST path is z/y/x, CARTO's was z/x/y -- the template, not
//     the code, knows the order);
//   - what a tile is: AR_TILE_FORMAT, PNG or baseline JPEG -- what the
//     provider is expected to serve. Each body is still sniffed
//     (tileBodySniff): Esri's metadata says MIXED, so a tile may be either;
//   - how its tones map onto the scope's ground: AR_TILE_TONE_*, applied to
//     each pixel's luma BEFORE the tint, lens and bezel, which stay the same
//     for every provider.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The URL buffer net/maptiles fetches with. The configured provider must fit
// it at the deepest zoom the scope can choose (tests/host/test_tile_provider).
static const size_t kTileUrlBytes = 192;

// "https://" + host + tmpl with {z} {x} {y} replaced by decimal integers.
// False (and out = "") when the result would not fit in cap, the template has
// any other brace, or the tile is not on the z grid (0 <= z <= 30,
// 0 <= x, y < 2^z). A false here means a config error, never a fetch.
bool tileUrlFormat(char* out, size_t cap, const char* host, const char* tmpl, int z, int x,
                   int y);

// L' = clamp(base + (pivot - L) * num / den, 0, 255), integer arithmetic with
// C's truncation toward zero, exactly as firmware/tools/tintpreview.py mirrors
// it. The identity is {0, 0, -1, 1}. den == 0 is treated as the identity.
struct TileTone {
  int base, pivot, num, den;
};
uint8_t tileToneApply(const TileTone& t, int lum);
// The same mapping for every L, so the resampler does one table read a pixel.
void tileToneLut(const TileTone& t, uint8_t lut[256]);

// The resampler's luma of one swap565 pixel (the byte order LovyanGFX
// sprites and logic/tile_decode write): channels widened by shifting, then
// (77 R + 150 G + 29 B) >> 8. tile_guard measures tiles with it too, so a
// threshold means the same thing in both places.
uint8_t swap565Luma(uint16_t px);

// Which decoder a tile body needs, from its first bytes alone: a JPEG starts
// with SOI and a marker (FF D8 FF), a PNG with its whole 8-byte signature.
// Anything else -- an HTML error page, a GIF, a truncated body -- is OTHER,
// which no decoder sees. A sniff names the path only; the path's validator
// (jpeg_check or png_check) still judges the body.
enum TileBody : uint8_t { TILEB_JPEG, TILEB_PNG, TILEB_OTHER };
TileBody tileBodySniff(const uint8_t* body, size_t len);
const char* tileBodyName(TileBody b);

