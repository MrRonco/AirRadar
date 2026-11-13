// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// maptiles.h — the base map (provider: config.h): fetch slippy tiles for the current
// view, stitch + blue-tint into a PSRAM RGB565 buffer sized MAP_SIZE².
//
// Ownership: the module owns two buffers (front shown by LVGL, back being
// written by the fetch task). When a stitch completes the task sets a ready
// flag; mapLoop() (loop context) swaps front/back and tells the UI.
#pragma once
#include "../core/state.h"
#include "../logic/map_sched.h"
#include <lvgl.h>

// setupDone: the first run is over (!uiFirstRunActive()). Until it is, the
// map neither fetches nor touches flash beyond the mount (logic/map_sched).
void mapBegin(bool setupDone);         // allocate buffers (PSRAM); safe if PSRAM absent
void mapLoop(uint32_t nowMs, bool setupDone);   // swap-in finished images; retry failed fetches
void mapRequestRefresh();              // call on boot / range / location change

// Front image for the UI (stable between mapLoop calls). NULL until first
// stitch lands or if map layer disabled/unavailable — UI shows the dark floor.
const lv_img_dsc_t* mapImage();
uint32_t mapGeneration();              // bumps on every swap so UI knows to re-set src
// Whose credit the front image needs (logic/map_sched): the configured
// provider's, or none when no map is shown. Loop context.
MapCredit mapImageCredit();

// Why the most recent fetch ended, as a short token for /metrics or
// /api/state (B12). "provider_placeholder" means the tile host answered with
// its own stand-in image (Esri's light-grey "Map data not yet available"
// tile, logic/tile_guard) and the map was refused rather than cached;
// "identical_tiles" means every tile was the same non-flat image -- some
// other placeholder, most likely (R2-C3). Either way the scope shows its axes until a
// real tile arrives. Loop context; never NULL.
enum MapReason : uint8_t {
  MAPR_NONE, MAPR_OK, MAPR_TILE_FETCH, MAPR_DECODE, MAPR_NO_MEMORY,
  MAPR_TLS_BUSY, MAPR_PLACEHOLDER, MAPR_IDENTICAL,
};
const char* mapStatusReason();
