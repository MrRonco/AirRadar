// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_guard.h — refuse a mosaic that is a provider's placeholder (B12).
#pragma once
#include <stddef.h>
#include <stdint.h>

enum TileGuard : uint8_t { TILEG_OK, TILEG_EMPTY, TILEG_PLACEHOLDER, TILEG_IDENTICAL };

struct MosaicGuard {
  uint32_t  firstHash;
  int       tiles;
  bool      allSame;
  bool      placeholder;
  bool      firstFlat;   // R2-C3: the first tile is one colour throughout
};

bool tileEtagIsPlaceholder(const char* etag);
void mosaicGuardInit(MosaicGuard& g);
// Record one fetched tile (a hash of its PNG bytes, its ETag or null, and
// whether its decoded pixels are a single colour -- tilePixelsFlat()).
// Returns false once the mosaic is known to be a placeholder: stop fetching.
bool mosaicGuardAdd(MosaicGuard& g, uint32_t tileHash, const char* etag, bool flat);
// True when all n pixels are the same value: open water on dark_nolabels.
bool tilePixelsFlat(const uint16_t* px, size_t n);
TileGuard mosaicGuardVerdict(const MosaicGuard& g);
const char* tileGuardName(TileGuard v);
