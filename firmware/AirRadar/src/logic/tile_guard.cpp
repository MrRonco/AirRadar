// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_guard.cpp — see tile_guard.h.
//
// Why (B12): in November 2026 the keyless basemaps.cartocdn.com endpoints
// began answering every z/x/y with HTTP 200, content-type image/png and the
// same 2,513-byte "API KEY REQUIRED" image, ETag "wm-<id>-dark". It is a
// perfectly valid 256x256 PNG, so the signature check and pngCheck() pass it,
// and the stitch would tint it and cache it in /mp/r<km> -- for good, since a
// cache hit never fetches again (rule 24). Two independent tells, because
// either alone can fail: the ETag can be stripped by a proxy, and a mosaic of
// identical tiles is what a placeholder looks like whatever its headers say.
#include "tile_guard.h"

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

bool tileEtagIsPlaceholder(const char* e) {
  if (!e) return false;
  if (e[0] == 'W' && e[1] == '/') e += 2;        // weak validator
  if (*e == '"') e++;
  return lower(e[0]) == 'w' && lower(e[1]) == 'm' && e[2] == '-';
}

void mosaicGuardInit(MosaicGuard& g) {
  g.firstHash = 0;
  g.tiles = 0;
  g.allSame = true;
  g.placeholder = false;
  g.firstFlat = false;
}

bool tilePixelsFlat(const uint16_t* px, size_t n) {
  if (!px || n == 0) return false;
  for (size_t i = 1; i < n; i++)
    if (px[i] != px[0]) return false;
  return true;
}

bool mosaicGuardAdd(MosaicGuard& g, uint32_t tileHash, const char* etag, bool flat) {
  if (g.placeholder) return false;
  if (tileEtagIsPlaceholder(etag)) { g.placeholder = true; return false; }
  if (g.tiles == 0) { g.firstHash = tileHash; g.firstFlat = flat; }
  else if (tileHash != g.firstHash) g.allSame = false;
  g.tiles++;
  return true;
}

// Identical tiles are only evidence with at least two to compare, and only
// when the tile has something on it. A real map repeats a tile across the
// whole mosaic exactly when it is all open water (R2-C3: a receiver at sea),
// and a water tile is one flat colour; the placeholder carries text.
TileGuard mosaicGuardVerdict(const MosaicGuard& g) {
  if (g.placeholder) return TILEG_PLACEHOLDER;
  if (g.tiles == 0) return TILEG_EMPTY;
  if (g.tiles >= 2 && g.allSame && !g.firstFlat) return TILEG_IDENTICAL;
  return TILEG_OK;
}

const char* tileGuardName(TileGuard v) {
  switch (v) {
    case TILEG_OK:          return "ok";
    case TILEG_EMPTY:       return "no_tiles";
    case TILEG_PLACEHOLDER: return "provider_placeholder";
    case TILEG_IDENTICAL:   return "identical_tiles";
  }
  return "?";
}
