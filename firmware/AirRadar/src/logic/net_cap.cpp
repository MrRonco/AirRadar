// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_cap.cpp — see net_cap.h.
#include "net_cap.h"
#include <string.h>

static bool validKind(NetKind k) { return (unsigned)k < (unsigned)NK_COUNT; }

static int popcount8(uint8_t m) {
  int n = 0;
  for (; m; m &= (uint8_t)(m - 1)) n++;
  return n;
}

// A want counts while its kind keeps asking. Expired wants are forgotten
// here, so a kind that gave up cannot hold the queue.
// Signed (code review round 1, M1): callers stamp from different millis()
// reads, so a want can be seen LATER than the ask that checks it. A negative
// age is a fresh want, never an expired one.
static bool wantLive(NetCap& c, int k, uint32_t nowMs) {
  if (!c.wanting[k]) return false;
  if ((int32_t)(nowMs - c.wantSeenMs[k]) > (int32_t)AR_NET_WANT_TTL_MS) {
    c.wanting[k] = false;
    return false;
  }
  return true;
}

// Does j's want come before k's? Older first (wrap-safe), then the lower kind.
static bool queuedBefore(int j, uint32_t jSince, int k, uint32_t kSince) {
  const int32_t d = (int32_t)(jSince - kSince);
  return d < 0 || (d == 0 && j < k);
}

void netCapInit(NetCap& c) { memset(&c, 0, sizeof(c)); }

NetCapVerdict netCapAsk(NetCap& c, NetKind k, uint8_t aliveMask, uint32_t nowMs,
                        uint8_t reliefMask) {
  if (!validKind(k) || (aliveMask & (1u << k))) return NCAP_KIND_BUSY;
  if (k == NK_FEEDER) return NCAP_GRANT;       // never deferred

  // k's place: its live want, or the back of the queue (now).
  const bool had = wantLive(c, k, nowMs);
  const uint32_t since = had ? c.wantSinceMs[k] : nowMs;

  const uint8_t counted = (uint8_t)(aliveMask & ~reliefMask & kNetOptionalMask);
  bool defer = popcount8(counted) >= AR_NET_OPTIONAL_MAX;
  for (int j = 0; j < NK_COUNT && !defer; j++) {
    if (j == k || !((kNetOptionalMask >> j) & 1u)) continue;
    if (wantLive(c, j, nowMs) && queuedBefore(j, c.wantSinceMs[j], k, since)) defer = true;
  }
  if (!defer) {
    c.wanting[k] = false;
    return NCAP_GRANT;
  }
  if (!had) {                                  // a new want: one count per spawn
    c.wanting[k] = true;
    c.wantSinceMs[k] = nowMs;
    c.deferredTotal++;                         // the one site (rule 18)
  }
  // Never moved back by an ask stamped earlier than the last one.
  if (!had || (int32_t)(nowMs - c.wantSeenMs[k]) > 0) c.wantSeenMs[k] = nowMs;
  return NCAP_DEFER;
}
