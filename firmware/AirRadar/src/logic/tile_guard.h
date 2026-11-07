// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_guard.h — refuse a mosaic that is a provider's placeholder (B12).
#pragma once
#include <stdint.h>

enum TileGuard : uint8_t { TILEG_OK, TILEG_EMPTY, TILEG_PLACEHOLDER, TILEG_IDENTICAL };

struct MosaicGuard {
  uint32_t  firstHash;
  int       tiles;
  bool      allSame;
  bool      placeholder;
};

bool tileEtagIsPlaceholder(const char* etag);
void mosaicGuardInit(MosaicGuard& g);
// Record one fetched tile (a hash of its PNG bytes, and its ETag or null).
// Returns false once the mosaic is known to be a placeholder: stop fetching.
bool mosaicGuardAdd(MosaicGuard& g, uint32_t tileHash, const char* etag);
TileGuard mosaicGuardVerdict(const MosaicGuard& g);
const char* tileGuardName(TileGuard v);
