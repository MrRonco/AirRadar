// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// write_limit.h — how often an unauthenticated client may change settings
// (review R2-S3).
//
// With no password, /save and the open part of /api/config stay usable by
// design -- and nothing limited how often. Alternating the home position
// forced a 15-tile TLS map fetch, a 750 KB flash write (rule 22: 150-300 ms of
// whole-screen shake each), a weather fetch and NVS writes, as fast as the
// fetches completed, indefinitely; toggling a display setting was an NVS
// write per request.
//
// One limiter for the whole device, not per address: per-address limits are
// what a LAN client with several aliases walks around. Any settings write
// must be at least minGapMs after the last one, and one that moves home
// (what triggers the map and weather refetch) at least homeMoveGapMs after
// the last move. An authenticated request -- possible only once a password
// exists -- is never limited, so the owner of a protected device never sees
// it. The cost is that a flood also delays the owner's own unauthenticated
// save by a few seconds; setting a password removes that.
//
// Plain C++17, no Arduino types. Times are millis() and wrap-safe.
#pragma once
#include <stdint.h>

struct WriteLimitCfg {
  uint32_t minGapMs;        // between any two unauthenticated writes
  uint32_t homeMoveGapMs;   // between two unauthenticated home moves
};

struct WriteLimiter {
  bool     any;
  uint32_t lastMs;
  bool     moved;
  uint32_t lastMoveMs;
};

void writeLimitInit(WriteLimiter* w);
// True if this write may go ahead. *retryS (if non-null) gets the seconds to
// wait, at least 1, for a Retry-After header.
bool writeLimitAllow(const WriteLimiter* w, uint32_t nowMs, bool authenticated,
                     bool movesHome, const WriteLimitCfg& cfg, uint32_t* retryS);
// Record a write that was applied.
void writeLimitNote(WriteLimiter* w, uint32_t nowMs, bool authenticated, bool movesHome);
