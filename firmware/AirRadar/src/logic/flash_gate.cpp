// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flash_gate.cpp — see flash_gate.h.
#include "flash_gate.h"

void flashGateInit(FlashGate& g) { g.lastOpMs = 0; g.any = false; }

// Callers stamped with two clocks in one loop pass: the map notes millis(), the
// route and logo writers (RAM only since v7.3.0) passed the pass's `now`,
// taken earlier (R3-C2). The guard stays: it costs nothing. So "a" may
// be a few ms AHEAD of "b" and still be the same moment. True when a is at
// most `skewMs` ahead of b -- the window in which an apparent future stamp is
// a same-pass write rather than one so old (> 2^31 ms) that int32 wrapped.
static bool aheadWithin(uint32_t a, uint32_t b, uint32_t skewMs) {
  const int32_t d = (int32_t)(a - b);
  return d > 0 && (uint32_t)d <= skewMs;
}

// A note never moves the gate backwards by a same-pass skew; anything else,
// including a fresh note after a gap of weeks, replaces it.
void flashGateNote(FlashGate& g, uint32_t nowMs) {
  if (!g.any || !aheadWithin(g.lastOpMs, nowMs, kFlashGateSkewMs)) g.lastOpMs = nowMs;
  g.any = true;
}

// Busy within guardMs after the last note, and while the note is a same-pass
// stamp ahead of nowMs. The rc2 unsigned difference read that second case as
// ~49 days old, so the gate opened in exactly the passes in which the map had
// just written a chunk (R3-C2).
bool flashGateQuiet(const FlashGate& g, uint32_t nowMs, uint32_t guardMs) {
  if (!g.any) return true;
  if (aheadWithin(g.lastOpMs, nowMs, kFlashGateSkewMs)) return false;
  return (uint32_t)(nowMs - g.lastOpMs) >= guardMs;
}

FlashWriteStep flashGateWriteStep(const FlashGate& g, bool opened, uint32_t nowMs,
                                  uint32_t guardMs) {
  if (opened) return FLASHW_CHUNK;
  return flashGateQuiet(g, nowMs, guardMs) ? FLASHW_OPEN : FLASHW_WAIT;
}
