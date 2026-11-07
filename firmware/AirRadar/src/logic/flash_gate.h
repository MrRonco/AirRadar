// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flash_gate.h — keep the three FATFS writers from landing on top of each
// other (rule 22, review R2-C8).
//
// The route flush, the logo save/evict and the map's chunked write each pay
// ~150-330 ms of blocked MSPI bus per operation, during which the panel's DMA
// starves and the whole screen shakes (rule 23). Each is rate-limited on its
// own, but nothing ordered them, so a route flush could land in the middle of
// a map write or a second after a logo save: two stalls where one gap would
// have done. The optional writers (routes, logos) now wait until no flash
// operation has happened for a guard period. The map's write is the one that
// does not wait -- it is chunked and already spaced -- but it is noted, so the
// others stay out of its way. No extra write anywhere: only timing moves.
#pragma once
#include <stdint.h>

struct FlashGate {
  uint32_t lastOpMs;
  bool     any;          // an operation has been noted since boot
};

void flashGateInit(FlashGate& g);
void flashGateNote(FlashGate& g, uint32_t nowMs);
// True when no operation was noted within the last guardMs (wrap-safe).
bool flashGateQuiet(const FlashGate& g, uint32_t nowMs, uint32_t guardMs);
