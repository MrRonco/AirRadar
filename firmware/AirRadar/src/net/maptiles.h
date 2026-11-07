// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// maptiles.h — CARTO dark_all base map: fetch slippy tiles for the current
// view, stitch + blue-tint into a PSRAM RGB565 buffer sized MAP_SIZE².
//
// Ownership: the module owns two buffers (front shown by LVGL, back being
// written by the fetch task). When a stitch completes the task sets a ready
// flag; mapLoop() (loop context) swaps front/back and tells the UI.
#pragma once
#include "../core/state.h"
#include <lvgl.h>

void mapBegin();                       // allocate buffers (PSRAM); safe if PSRAM absent
void mapLoop(uint32_t nowMs);          // swap-in finished images; retry failed fetches
void mapRequestRefresh();              // call on boot / range / location change

// Front image for the UI (stable between mapLoop calls). NULL until first
// stitch lands or if map layer disabled/unavailable — UI shows the dark floor.
const lv_img_dsc_t* mapImage();
uint32_t mapGeneration();              // bumps on every swap so UI knows to re-set src

// Why the most recent fetch ended, as a short token for /metrics or
// /api/state (B12). "provider_placeholder" means the tile host answered with
// its own stand-in image (today: CARTO's "API KEY REQUIRED" tile, marked by
// its ETag) and the map was refused rather than cached; "identical_tiles"
// means every tile was the same non-flat image -- a placeholder whose mark was
// stripped, most likely (R2-C3). Either way the scope shows its axes until a
// real tile arrives. Loop context; never NULL.
enum MapReason : uint8_t {
  MAPR_NONE, MAPR_OK, MAPR_TILE_FETCH, MAPR_DECODE, MAPR_NO_MEMORY,
  MAPR_TLS_BUSY, MAPR_PLACEHOLDER, MAPR_IDENTICAL,
};
const char* mapStatusReason();
