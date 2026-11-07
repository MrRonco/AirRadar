// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_slot.h — one fetched tile body into its slot of the map mosaic.
//
// By what the body IS, not what the provider is configured as: Esri's
// metadata says MIXED (code review C-L7), so each body is sniffed
// (logic/tile_provider) and goes to its own validator and decoder -- JPEG
// through logic/tile_decode straight into the slot, PNG through png_check and
// LovyanGFX's decoder via a sprite. Both leave swap565 in the slot, which
// maptiles' resampler reads either way. Split out of net/maptiles.cpp, which
// had reached the 800-line cap (code review C-L10). Fetch task only.
#pragma once
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>
#include <stddef.h>
#include <stdint.h>
#include "../logic/tile_guard.h"

struct TileSlotJob {
  const uint8_t* body;    // the whole tile body
  size_t         len;
  size_t         maxLen;  // the body byte cap (jpeg_check refuses more)
  uint16_t*      slot;    // the slot's top-left pixel in the mosaic
  size_t         stride;  // mosaic width in pixels
  uint16_t       edge;    // tile width and height in pixels
  void*          pool;    // TJpgDec memory (kTileJpegPoolBytes, 4-aligned)
  size_t         poolLen;
  int            gx, gy;  // grid slot, for the log
};

// True with the slot written and stats measured in it (logic/tile_guard: flat
// is open water, a bright tile the provider's no-data stand-in). False, with
// the reason logged, on anything refused or undecodable; the slot may then
// hold a partial tile, which the caller discards with the whole mosaic.
// spr: the PNG path's decode target, created on the first PNG tile unless
// the caller already made it.
bool tileSlotDecode(LGFX_Sprite& spr, const TileSlotJob& j, TileStats& stats);
