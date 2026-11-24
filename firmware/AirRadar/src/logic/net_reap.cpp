// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_reap.cpp — see net_reap.h.
#include "net_reap.h"
#include <string.h>

static bool validKind(NetKind k) { return (unsigned)k < (unsigned)NK_COUNT; }

static int popcount8(uint8_t m) {
  int n = 0;
  for (; m; m &= (uint8_t)(m - 1)) n++;
  return n;
}

uint32_t netReapStuckMs(NetKind k) {
  return k == NK_MAP ? (uint32_t)AR_NET_MAP_STUCK_MS : (uint32_t)AR_NET_TASK_STUCK_MS;
}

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

void netReapStarted(NetReap& r, NetKind k, uint32_t nowMs) {
  if (!netReapKindFree(r, k)) return;          // never spawned over a live slot
  NetSlot& s = r.slot[k];
  s.used = true;
  s.stuckReported = false;
  s.spawnMs = nowMs;
  r.startedTotal++;                            // the one site (rule 18)
}

void netReapCreateFailed(NetReap& r, NetKind k) {
  (void)k;            // any kind: the device made the request either way
  r.createFailedTotal++;                       // the one site (rule 18)
}

uint32_t netReapAliveCount(const NetReap& r) {
  return (uint32_t)popcount8(netReapAliveMask(r));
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
  // Signed (code review round 2, N1): a spawn stamped after the caller's
  // `now` (a tap handler spawning after loop() read millis()) is 0 ms old,
  // not 49 days old. Every threshold is far below INT32_MAX.
  const int32_t age = (int32_t)(nowMs - s.spawnMs);
  if (!s.stuckReported && age >= 0 && (uint32_t)age >= netReapStuckMs(k)) {
    s.stuckReported = true;
    r.stuckTotal++;
    return NRA_STUCK;
  }
  return NRA_NONE;
}

uint8_t netReapStuckMask(const NetReap& r) {
  uint8_t m = 0;
  for (int k = 0; k < NK_COUNT; k++)
    if (r.slot[k].used && r.slot[k].stuckReported) m |= (uint8_t)(1u << k);
  return m;
}

uint8_t netReapReliefMask(const NetReap& r) {
  const uint8_t stuck = (uint8_t)(netReapStuckMask(r) & kNetOptionalMask);
  uint8_t m = 0;
  int n = 0;
  for (int k = 0; k < NK_COUNT && n < AR_NET_STUCK_RELIEF_MAX; k++)
    if ((stuck >> k) & 1u) {
      m |= (uint8_t)(1u << k);
      n++;
    }
  return m;
}

bool netReapMaySpawn(const NetReap& r, NetKind k) {
  if (!netReapKindFree(r, k)) return false;
  if (k == NK_FEEDER) return true;
  const uint8_t counted = (uint8_t)(netReapAliveMask(r) & ~netReapReliefMask(r) & kNetOptionalMask);
  return popcount8(counted) < AR_NET_OPTIONAL_MAX;
}
