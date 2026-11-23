// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_reap.cpp — see net_reap.h.
#include "net_reap.h"
#include <string.h>

static bool validKind(NetKind k) { return (unsigned)k < (unsigned)NK_COUNT; }

void netReapInit(NetReap& r) { memset(&r, 0, sizeof(r)); }

bool netReapKindFree(const NetReap& r, NetKind k) {
  return validKind(k) && !r.slot[k].used;
}

uint8_t netReapAliveMask(const NetReap& r) {
  uint8_t m = 0;
  for (int k = 0; k < NK_COUNT; k++)
    if (r.slot[k].used) m |= (uint8_t)(1u << k);
  return m;
}

void netReapStarted(NetReap& r, NetKind k, bool internalStack, uint32_t nowMs) {
  if (!netReapKindFree(r, k)) return;          // never spawned over a live slot
  NetSlot& s = r.slot[k];
  s.used = true;
  s.internalStack = internalStack;
  s.stuckReported = false;
  s.spawnMs = nowMs;
  if (internalStack) r.internalTotal++;        // the one site (rule 18)
}

NetReapAct netReapStep(NetReap& r, NetKind k, bool parked, bool suspended, uint32_t nowMs) {
  if (!validKind(k)) return NRA_NONE;
  NetSlot& s = r.slot[k];
  if (!s.used) return NRA_NONE;
  if (parked && suspended) {                   // finished, and not running anywhere
    s.used = false;
    r.reapedTotal++;
    return NRA_REAP;
  }
  if (!s.stuckReported && (uint32_t)(nowMs - s.spawnMs) >= (uint32_t)AR_NET_TASK_STUCK_MS) {
    s.stuckReported = true;
    r.stuckTotal++;
    return NRA_STUCK;
  }
  return NRA_NONE;
}
