// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flash_gate.cpp — see flash_gate.h.
#include "flash_gate.h"

void flashGateInit(FlashGate& g) { g.lastOpMs = 0; g.any = false; }

void flashGateNote(FlashGate& g, uint32_t nowMs) { g.lastOpMs = nowMs; g.any = true; }

bool flashGateQuiet(const FlashGate& g, uint32_t nowMs, uint32_t guardMs) {
  if (!g.any) return true;
  return (uint32_t)(nowMs - g.lastOpMs) >= guardMs;   // unsigned: wrap-safe
}
