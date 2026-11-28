// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// write_limit.cpp — see write_limit.h.
#include "write_limit.h"
#include <string.h>

void writeLimitInit(WriteLimiter* w) { memset(w, 0, sizeof(*w)); }

// Time still to wait for a gap that started at `since`; 0 if it has passed.
static uint32_t left(uint32_t now, uint32_t since, uint32_t gap) {
  const uint32_t elapsed = now - since;            // unsigned: wrap-safe
  return elapsed < gap ? gap - elapsed : 0;
}

bool writeLimitAllow(const WriteLimiter* w, uint32_t nowMs, bool authenticated,
                     bool movesHome, const WriteLimitCfg& cfg, uint32_t* retryS) {
  if (retryS) *retryS = 0;
  if (authenticated) return true;
  uint32_t wait = w->any ? left(nowMs, w->lastMs, cfg.minGapMs) : 0;
  if (movesHome && w->moved) {
    const uint32_t m = left(nowMs, w->lastMoveMs, cfg.homeMoveGapMs);
    if (m > wait) wait = m;
  }
  if (!wait) return true;
  if (retryS) *retryS = (wait + 999u) / 1000u;
  return false;
}

void writeLimitNote(WriteLimiter* w, uint32_t nowMs, bool authenticated, bool movesHome) {
  if (authenticated) return;
  w->any = true;
  w->lastMs = nowMs;
  if (movesHome) {
    w->moved = true;
    w->lastMoveMs = nowMs;
  }
}
