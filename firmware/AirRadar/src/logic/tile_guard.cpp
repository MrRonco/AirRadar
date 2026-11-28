// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_guard.cpp — see tile_guard.h.
//
// Why: a tile host can answer HTTP 200 with a perfectly valid image that is
// not a map. In November 2026 the keyless CARTO endpoint (B12) began serving
// one "API KEY REQUIRED" PNG for every z/x/y; the stitch would have tinted
// it and cached it for good, since a cache hit never fetches again (rule 24).
// CARTO marked it with an ETag, and that rule went with CARTO.
//
// Esri World Dark Gray Base has its own stand-in: past its coverage it
// serves one light-grey "Map data not yet available" JPEG (measured: mean
// luma 204.7, against 65-76 for real tiles; tests/host/test_tile_guard.cpp).
// Two independent tells, because either alone can fail:
//   - a tile far brighter than this dark provider ever draws is a stand-in
//     (AR_TILE_NODATA_LUMA, a property of the provider, so it lives with
//     the provider in config.h);
//   - a mosaic of identical, non-flat tiles is what any placeholder looks
//     like, whatever its brightness. Identical FLAT tiles are open water
//     (R2-C3: a receiver at sea) and are a real map.
#include "tile_guard.h"
#include "tile_provider.h"

TileStats tileSlotStats(const uint16_t* slot, size_t stride, uint16_t edge) {
  TileStats s = {false, 0};
  if (!slot || edge == 0) return s;
  const uint16_t first = slot[0];
  bool flat = true;
  uint32_t sum = 0;                         // 65,536 x 255 fits easily
  for (size_t y = 0; y < edge; y++) {
    const uint16_t* row = slot + y * stride;
    for (size_t x = 0; x < edge; x++) {
      flat = flat && row[x] == first;
      sum += swap565Luma(row[x]);
    }
  }
  s.flat = flat;
  s.meanLuma = (uint8_t)(sum / ((uint32_t)edge * edge));
  return s;
}

void mosaicGuardInit(MosaicGuard& g, uint16_t noDataLuma) {
  g.firstHash = 0;
  g.tiles = 0;
  g.allSame = true;
  g.noData = false;
  g.firstFlat = false;
  g.noDataLuma = noDataLuma;
}

bool mosaicGuardAdd(MosaicGuard& g, uint32_t tileHash, const TileStats& st) {
  if (g.noData) return false;
  if (st.meanLuma >= g.noDataLuma) { g.noData = true; return false; }
  if (g.tiles == 0) { g.firstHash = tileHash; g.firstFlat = st.flat; }
  else if (tileHash != g.firstHash) g.allSame = false;
  g.tiles++;
  return true;
}

// Identical tiles are only evidence with at least two to compare, and only
// when the tile has something on it (see above).
TileGuard mosaicGuardVerdict(const MosaicGuard& g) {
  if (g.noData) return TILEG_PLACEHOLDER;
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
