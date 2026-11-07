// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// backoff.cpp — see backoff.h.
#include "backoff.h"

void backoffInit(Backoff& b, uint32_t baseMs, uint32_t capMs) {
  b.baseMs = baseMs ? baseMs : 1;
  b.capMs = capMs < b.baseMs ? b.baseMs : capMs;
  backoffReset(b);
}

bool backoffReady(const Backoff& b, uint32_t nowMs) {
  return !b.armed || (int32_t)(nowMs - b.untilMs) >= 0;
}

void backoffFail(Backoff& b, uint32_t nowMs) {
  b.untilMs = nowMs + b.curMs;
  b.armed = true;
  if (b.fails < UINT16_MAX) b.fails++;
  // Doubling in 64 bits so a cap near UINT32_MAX cannot overflow.
  const uint64_t next = (uint64_t)b.curMs * 2u;
  b.curMs = next > b.capMs ? b.capMs : (uint32_t)next;
}

void backoffReset(Backoff& b) {
  b.curMs = b.baseMs;
  b.untilMs = 0;
  b.fails = 0;
  b.armed = false;
}
