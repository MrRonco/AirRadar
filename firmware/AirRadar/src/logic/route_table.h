// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// route_table.h — the persistent callsign -> route cache, as plain data.
//
// Threading (security review C6): this table is LOOP-CONTEXT ONLY. The route
// task used to call routeStore() itself, on core 0, with no lock -- memmove of
// 191 records, n++ before the record was written -- while loop() matched
// against it and flushed it to /rt/tbl. A torn record could attach another
// flight's origin to a callsign, and be written to flash and reloaded at boot.
// The task now posts its answer through the g_routeRes* slot like every other
// result, and enrichApplyRoute() (loop) is the only writer. There is no lock
// because there is no second thread.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The /rt/tbl record. Layout is the on-flash format: do not reorder. The file
// has no header, so a layout change must also change the path or add a key
// (rule 24), or an old table loads as valid-looking records.
struct RouteRec { char cs[10]; char org[5]; char dst[5]; char air[28]; };
static_assert(sizeof(RouteRec) == 48, "/rt/tbl record layout");

struct RouteTable {
  RouteRec* recs;
  int       cap, n;
  bool      dirty;
  uint32_t  dirtySinceMs;   // first change since the last flush: the max bound
  uint32_t  lastStoreMs;    // latest change: the quiet period
  bool      retryPending;   // the last flush could not be written
  uint32_t  failedAtMs;     // ... at this time: the retry runs from here
  uint8_t   failStreak;     // consecutive failed writes: the retry doubles
  bool      flushedOnce;    // a write has succeeded since boot
  uint32_t  lastFlushMs;    // ... last at this time: the minimum gap
};

// The flush schedule, in milliseconds. The firmware passes AR_ROUTE_FLUSH_*.
struct RouteFlushTimes {
  uint32_t quietMs;   // due this long after the LAST store (and minGapMs) ...
  uint32_t maxMs;     // ... or this long after the FIRST unsaved one
  uint32_t retryMs;   // after a failed write: this long after the failure, doubling
  uint32_t minGapMs;  // the quiet path waits this long after the last good write
};

void routeTableInit(RouteTable& t, RouteRec* storage, int cap);

// THE cache key for a callsign: [A-Za-z0-9] only, upper-cased, at most 9
// characters; "" when nothing is left. Lookup and store both use it -- they
// used to use two different keys, so any callsign with a non-alphanumeric
// character never hit the cache.
void routeKeyFromCallsign(const char* callsign, char out[sizeof(RouteRec::cs)]);

int  routeFind(const RouteTable& t, const char* key);   // -1 if absent

// Insert or update; evicts the oldest when full. Returns true only if the
// table actually changed -- re-storing an identical record must not dirty it,
// or every cache hit would cost a flash write (rule 22).
bool routeStore(RouteTable& t, const char* key, const char* org, const char* dst,
                const char* air, uint32_t nowMs);

// Due once quietMs have passed since the LAST store AND minGapMs since the
// last successful write (none yet after boot), or maxMs since the first
// unsaved store, whichever comes first. Every flush is a whole-screen shake
// (rule 22): steady traffic gets one per maxMs, sparse traffic at most one
// per minGapMs. v7.2.6 had the quiet period alone, so a busy day never
// saved; v7.3.0 rc2 timed quietMs from the FIRST store, a flush every 15 min
// all day long; the quiet period alone still flushed after every store
// that came more than quietMs apart (review M1).
// After routeFlushFailed() only the retry counts, so the passed bound cannot
// make it a retry per loop pass and new stores cannot push it later.
// Every stamp may be up to kFlashGateSkewMs AHEAD of nowMs (a store stamped
// millis() later in the same pass, review L1): that reads as no time elapsed.
bool routeFlushDue(const RouteTable& t, uint32_t nowMs, const RouteFlushTimes& tm);
// Written: clean, no retry, backoff reset, the gap starts at nowMs. The next
// store restarts the quiet period and the bound.
void routeMarkFlushed(RouteTable& t, uint32_t nowMs);
// Review M2: a deliberate reboot writes a dirty table first, whatever the
// timers say (the loss window is up to maxMs of routes).
bool routeFlushNowNeeded(const RouteTable& t);

// After reading n raw records from flash into t.recs: drop records with a
// field that is not NUL-terminated within its width or that fails validation,
// compact, and set t.n.
// Returns the number kept.
int  routeLoadSanitize(RouteTable& t, int nRead);

// R2-C8: the flush could not be written (open failed, short write). The table
// stays dirty and is due again RouteFlushTimes::retryMs after nowMs (never
// later than quietMs would be), instead of being marked clean and waiting for
// an unrelated store to dirty it again. Each further failure in a row doubles
// the wait, up to maxMs (review L2: a dead partition is not a stall every
// 5 min forever); a success resets it. The minimum gap does not apply: it
// counts from the last GOOD write, and the attempt that failed was already
// held by it.
void routeFlushFailed(RouteTable& t, uint32_t nowMs);

// S9: adsbdb's answer held to the cache's alphabets before it is stored or
// shown: an airport that is not "" or [A-Z0-9]{3,4} becomes "" (unknown), and
// the airline keeps only textFreeClean's printable set.
void routeCleanResult(const char* org, const char* dst, const char* air,
                      char outOrg[sizeof(RouteRec::org)], char outDst[sizeof(RouteRec::dst)],
                      char outAir[sizeof(RouteRec::air)]);
