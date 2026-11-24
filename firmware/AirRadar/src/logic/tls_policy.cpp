// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tls_policy.cpp — see tls_policy.h.
#include "tls_policy.h"
#include "../config.h"

// Skipping polls must not cost the tracks their "fresh" state: the poll that
// finally preempts lands at most (deferred + 1) cadences after the last fix.
static_assert((AR_TLS_FEED_DEFER_POLLS + 1) * AR_POLL_CLOUD_MS < AR_STALE_TRACK_MS,
              "deferring cloud polls would turn every track translucent");

TlsDecision tlsDecide(bool busy, bool yieldWanted, bool essential, bool heapOk) {
  if (busy) return TLS_DENY_BUSY;
  if (essential) return TLS_GRANT;          // the feed is exempt from the floor
  if (yieldWanted) return TLS_DENY_YIELD;   // promised to the waiting feed
  return heapOk ? TLS_GRANT : TLS_DENY_HEAP;
}

bool tlsSpawnHeapOk(uint32_t freeB, uint32_t largestB, uint32_t taskCost) {
  // 64-bit sums: a cost near UINT32_MAX must fail, not wrap to a small floor.
  return (uint64_t)freeB >= (uint64_t)AR_TLS_HEAP_FLOOR + taskCost &&
         (uint64_t)largestB >= (uint64_t)AR_TLS_BLOCK_FLOOR + taskCost;
}

bool heapShutNote(HeapShutEpisodes& e, bool ok, uint32_t nowMs) {
  // Unsigned differences throughout: wrap-safe.
  const bool holdPassed = nowMs - e.lastShutMs >= AR_NET_HEAP_SHUT_HOLD_MS;
  if (!ok) {
    if (!e.shut || holdPassed) e.total++;   // the one site (rule 18)
    e.shut = true;
    e.lastShutMs = nowMs;
  } else if (e.shut && holdPassed) {
    e.shut = false;
  }
  e.lastShut = !ok;
  return ok;
}

// v7.3.0-rc1 preempted on every poll, so a 15-tile mosaic was torn down and
// re-handshaken two or three times (R2-C5). The first busy poll now just
// waits for the next one; the one after that preempts as before.
bool tlsFeedShouldPreempt(uint8_t deferredInARow) {
  return deferredInARow >= AR_TLS_FEED_DEFER_POLLS;
}
