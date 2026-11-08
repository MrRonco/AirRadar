// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// route_table.cpp — see route_table.h.
#include "route_table.h"
#include "flash_gate.h"
#include "text_valid.h"
#include <string.h>

static void copyField(char* dst, size_t cap, const char* src) {
  size_t i = 0;
  for (; src && src[i] && i + 1 < cap; i++) dst[i] = src[i];
  dst[i] = '\0';
}

void routeTableInit(RouteTable& t, RouteRec* storage, int cap) {
  t.recs = storage;
  t.cap = storage && cap > 0 ? cap : 0;
  t.n = 0;
  t.dirty = false;
  t.dirtySinceMs = 0;
  t.lastStoreMs = 0;
  t.retryPending = false;
  t.failedAtMs = 0;
  t.failStreak = 0;
  t.flushedOnce = false;
  t.lastFlushMs = 0;
}

static bool isAlnum(char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

void routeKeyFromCallsign(const char* cs, char out[sizeof(RouteRec::cs)]) {
  size_t n = 0;
  for (; cs && *cs && n + 1 < sizeof(RouteRec::cs); cs++) {
    if (!isAlnum(*cs)) continue;
    out[n++] = (*cs >= 'a' && *cs <= 'z') ? (char)(*cs - 'a' + 'A') : *cs;
  }
  out[n] = '\0';
}

int routeFind(const RouteTable& t, const char* key) {
  if (!key || !key[0]) return -1;
  for (int i = 0; i < t.n; i++)
    if (!strcmp(t.recs[i].cs, key)) return i;
  return -1;
}

static bool sameRecord(const RouteRec& r, const char* org, const char* dst, const char* air) {
  RouteRec want;
  memset(&want, 0, sizeof(want));
  copyField(want.org, sizeof(want.org), org);
  copyField(want.dst, sizeof(want.dst), dst);
  copyField(want.air, sizeof(want.air), air);
  return !strcmp(r.org, want.org) && !strcmp(r.dst, want.dst) && !strcmp(r.air, want.air);
}

// The fields as routeCleanResult() leaves them. Store refuses anything else,
// so the table -- and /rt/tbl -- can only ever hold clean records (S9).
static bool fieldsValid(const char* org, const char* dst, const char* air) {
  return textAirportValid(org) && textAirportValid(dst) &&
         textIsFree(air ? air : "", sizeof(RouteRec::air));
}

bool routeStore(RouteTable& t, const char* key, const char* org, const char* dst,
                const char* air, uint32_t nowMs) {
  if (!t.recs || t.cap <= 0 || !key || !key[0]) return false;
  if (!fieldsValid(org ? org : "", dst ? dst : "", air)) return false;
  int i = routeFind(t, key);
  if (i >= 0 && sameRecord(t.recs[i], org, dst, air)) return false;
  if (i < 0) {
    // Full: drop the oldest. Traffic turns over, and a stale entry costs one
    // needless lookup, not a wrong answer.
    if (t.n >= t.cap) {
      memmove(t.recs, t.recs + 1, (size_t)(t.cap - 1) * sizeof(RouteRec));
      t.n = t.cap - 1;
    }
    i = t.n;
  }
  RouteRec r;                       // built whole, then placed: never half-written
  memset(&r, 0, sizeof(r));
  copyField(r.cs, sizeof(r.cs), key);
  copyField(r.org, sizeof(r.org), org);
  copyField(r.dst, sizeof(r.dst), dst);
  copyField(r.air, sizeof(r.air), air);
  t.recs[i] = r;
  if (i == t.n) t.n++;
  if (!t.dirty) t.dirtySinceMs = nowMs;
  t.lastStoreMs = nowMs;
  t.dirty = true;
  return true;
}

// Time since a stamp. Unsigned, so right across the millis() wrap as long
// as no interval reaches 49.7 days (the longest a dirty table lives is the
// 4 h bound or a capped retry). A stamp up to kFlashGateSkewMs AHEAD of now
// is a same-pass millis() taken after the caller's `now` (review L1, the
// flash_gate R3-C2 case) and counts as nothing elapsed, not as ~49.7 days.
// lastFlushMs alone can be weeks old; one misread there holds a quiet flush
// for at most minGapMs, once per 49.7 days without a flush.
static uint32_t since(uint32_t nowMs, uint32_t stampMs) {
  const int32_t ahead = (int32_t)(stampMs - nowMs);
  if (ahead > 0 && (uint32_t)ahead <= kFlashGateSkewMs) return 0;
  return nowMs - stampMs;
}

// The wait after the failStreak-th failure in a row: retryMs (clamped to the
// quiet period, so a retry is never later than the flush it replaces), then
// doubling, capped at the bound.
static uint32_t retryWait(const RouteTable& t, const RouteFlushTimes& tm) {
  uint32_t wait = tm.retryMs < tm.quietMs ? tm.retryMs : tm.quietMs;
  for (int i = 1; i < t.failStreak && wait < tm.maxMs; i++)
    wait = wait > tm.maxMs / 2 ? tm.maxMs : wait * 2;
  return wait < tm.maxMs ? wait : tm.maxMs;
}

bool routeFlushDue(const RouteTable& t, uint32_t nowMs, const RouteFlushTimes& tm) {
  if (!t.dirty) return false;
  if (t.retryPending) return since(nowMs, t.failedAtMs) >= retryWait(t, tm);
  if (since(nowMs, t.dirtySinceMs) >= tm.maxMs) return true;
  const bool gapOk = !t.flushedOnce || since(nowMs, t.lastFlushMs) >= tm.minGapMs;
  return gapOk && since(nowMs, t.lastStoreMs) >= tm.quietMs;
}

void routeMarkFlushed(RouteTable& t, uint32_t nowMs) {
  t.dirty = false;
  t.retryPending = false;
  t.failStreak = 0;
  t.flushedOnce = true;
  t.lastFlushMs = nowMs;
}

bool routeFlushNowNeeded(const RouteTable& t) { return t.recs && t.dirty; }

// A record is replayable only if it is what routeStore() could have written:
// a non-empty canonical key. Anything else came from a torn write, an older
// layout or a hand-edited file, and is dropped rather than guessed at.
static bool recordValid(const RouteRec& r) {
  if (!r.cs[0]) return false;
  char key[sizeof(RouteRec::cs)];
  routeKeyFromCallsign(r.cs, key);
  // S9: a v7.2.6 table holds adsbdb's text unvalidated. A record today's
  // store would refuse is dropped, not replayed; the route is fetched again.
  return !strcmp(key, r.cs) && fieldsValid(r.org, r.dst, r.air);
}

// Every store goes through strlcpy, so a field with no NUL inside its own
// width was not written by routeStore(): a torn write, an older layout or a
// foreign file. It is dropped. (R2-C2: this used to force a NUL into the
// last byte instead, which turned an all-'A' record into a "valid" route.)
// recordValid()'s readers are each length-bounded as well, so this is not
// what keeps them inside the record today; it states the precondition once
// instead of leaving it a property of every validator a later change adds.
static bool fieldsTerminated(const RouteRec& r) {
  return memchr(r.cs, 0, sizeof(r.cs)) && memchr(r.org, 0, sizeof(r.org)) &&
         memchr(r.dst, 0, sizeof(r.dst)) && memchr(r.air, 0, sizeof(r.air));
}

int routeLoadSanitize(RouteTable& t, int nRead) {
  const int n = nRead < 0 ? 0 : (nRead > t.cap ? t.cap : nRead);
  int kept = 0;
  for (int i = 0; i < n; i++) {
    const RouteRec r = t.recs[i];
    if (!fieldsTerminated(r) || !recordValid(r)) continue;
    bool dup = false;               // the later copy would never be found
    for (int j = 0; j < kept && !dup; j++) dup = !strcmp(t.recs[j].cs, r.cs);
    if (dup) continue;
    t.recs[kept++] = r;
  }
  t.n = kept;
  t.dirty = false;
  t.retryPending = false;
  t.failStreak = 0;
  return kept;
}

void routeCleanResult(const char* org, const char* dst, const char* air,
                      char outOrg[sizeof(RouteRec::org)], char outDst[sizeof(RouteRec::dst)],
                      char outAir[sizeof(RouteRec::air)]) {
  copyField(outOrg, sizeof(RouteRec::org), textAirportValid(org) ? org : "");
  copyField(outDst, sizeof(RouteRec::dst), textAirportValid(dst) ? dst : "");
  textFreeClean(air, outAir, sizeof(RouteRec::air));
}

void routeFlushFailed(RouteTable& t, uint32_t nowMs) {
  // Its own timer, not a backdated dirtySinceMs: with the quiet period and
  // the bound both in play, backdating one leaves the other free to fire on
  // the next pass (the bound had usually passed already) or to push the
  // retry out with every new store.
  t.dirty = true;
  t.retryPending = true;
  t.failedAtMs = nowMs;
  if (t.failStreak < 255) t.failStreak++;
}
