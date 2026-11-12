// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logo_slots.cpp — see logo_slots.h.
#include "logo_slots.h"
#include <string.h>

void logoEntriesInit(LogoEntry* e, int n) {
  for (int i = 0; i < n; i++) {
    memset(&e[i], 0, sizeof(e[i]));
    e[i].state = LOGO_UNKNOWN;
  }
}

int logoFind(const LogoEntry* e, int n, const char* key) {
  if (!key || !key[0]) return -1;           // "" names a free slot, never a key
  for (int i = 0; i < n; i++)
    if (!strncmp(e[i].key, key, sizeof(e[i].key))) return i;
  return -1;
}

uint32_t logoAge(uint32_t nowMs, uint32_t lastUseMs) {
  const int32_t d = (int32_t)(nowMs - lastUseMs);
  return d > 0 ? (uint32_t)d : 0;
}

int logoSlotFor(const LogoEntry* e, int n, const char* key, uint32_t nowMs) {
  const int own = logoFind(e, n, key);
  if (own >= 0) return own;
  int best = -1;
  uint32_t bestAge = 0;
  for (int i = 0; i < n; i++) {
    if (!e[i].key[0]) return i;
    const uint32_t age = logoAge(nowMs, e[i].lastUse);
    if (best < 0 || age > bestAge) { best = i; bestAge = age; }
  }
  return best;
}

LogoLaunch logoLaunch(LogoEntry* e, int n, const char* key, uint32_t nowMs,
                      LogoLaunchPort& port, uint32_t badMs, uint32_t badCapMs,
                      int* outSlot) {
  *outSlot = -1;
  // The gate first: no slot is even chosen while it is shut (SEC-M1).
  if (!port.gateOpen()) return LOGOL_GATE_SHUT;
  const int slot = logoSlotFor(e, n, key, nowMs);
  if (slot < 0 || !port.pixReady(slot)) return LOGOL_NO_PIX;
  if (!port.spawn(slot)) return LOGOL_SPAWN_FAILED;
  // The task exists: now the slot changes hands. Loop context, so nothing
  // reads the entry between the spawn and this claim.
  LogoEntry& s = e[slot];
  if (strncmp(s.key, key, sizeof(s.key)) != 0) {   // a new airline in this slot
    backoffInit(s.bad, badMs, badCapMs);
    strncpy(s.key, key, sizeof(s.key) - 1);
    s.key[sizeof(s.key) - 1] = 0;
  }
  s.state = LOGO_PENDING;
  s.lastUse = nowMs;
  *outSlot = slot;
  return LOGOL_STARTED;
}

uint32_t logoLaunchRetryMs(LogoLaunch r, uint32_t gateShutMs, uint32_t spawnFailMs) {
  switch (r) {
    case LOGOL_GATE_SHUT:    return gateShutMs;
    case LOGOL_NO_PIX:       // PSRAM exhausted: no better in a tick than now
    case LOGOL_SPAWN_FAILED: return spawnFailMs;
    case LOGOL_STARTED:      break;
  }
  return 0;
}
