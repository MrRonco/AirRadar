// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// backoff.h — capped exponential backoff on a wrapping millisecond clock.
//
// Every automatic network retry in this firmware costs a 12 KB internal
// stack and usually a ~35 KB TLS handshake (rule 11). A retry with a fixed
// short delay is therefore a fragmentation engine the moment the far end
// stays broken -- that is how the map prefetch reached 40 spawns a minute
// (security review C1). Failures double the wait up to a cap; a success or a
// reason to believe things changed resets it.
#pragma once
#include <stdint.h>

struct Backoff {
  uint32_t baseMs, capMs;
  uint32_t curMs;       // the wait the NEXT failure will impose
  uint32_t untilMs;     // valid while armed
  uint16_t fails;       // consecutive failures since the last reset
  bool     armed;
};

void backoffInit(Backoff& b, uint32_t baseMs, uint32_t capMs);
// Not armed, or the wait has elapsed. Safe across the 49-day millis() wrap.
bool backoffReady(const Backoff& b, uint32_t nowMs);
// Record a failure at nowMs: wait curMs from now, then double (capped).
void backoffFail(Backoff& b, uint32_t nowMs);
// Success, or a changed situation: forget the history.
void backoffReset(Backoff& b);
