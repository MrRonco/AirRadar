// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_guard.h — refuse a mosaic that is a provider's stand-in, not a map.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum TileGuard : uint8_t { TILEG_OK, TILEG_EMPTY, TILEG_PLACEHOLDER, TILEG_IDENTICAL };

// What one decoded tile looks like, measured in its mosaic slot.
struct TileStats {
  bool    flat;       // every pixel one value: open water
  uint8_t meanLuma;   // swap565Luma() averaged over the tile
};
// slot: the tile's top-left pixel, swap565; stride: mosaic width in pixels;
// edge: the tile's width and height. A null slot or zero edge is not flat.
TileStats tileSlotStats(const uint16_t* slot, size_t stride, uint16_t edge);

struct MosaicGuard {
  uint32_t firstHash;
  int      tiles;
  bool     allSame;
  bool     noData;      // a provider "no data" stand-in was seen
  bool     firstFlat;   // R2-C3: the first tile is one colour throughout
  uint16_t noDataLuma;  // a tile at least this bright is a stand-in (>255: never)
};

// noDataLuma: AR_TILE_NODATA_LUMA, the provider's own threshold.
void mosaicGuardInit(MosaicGuard& g, uint16_t noDataLuma);
// Record one fetched tile: a hash of its body bytes and its measured stats.
// Returns false once the mosaic is known to be a stand-in: stop fetching.
bool mosaicGuardAdd(MosaicGuard& g, uint32_t tileHash, const TileStats& st);
TileGuard mosaicGuardVerdict(const MosaicGuard& g);
const char* tileGuardName(TileGuard v);
