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

// The /rt/tbl record. Layout is the on-flash format: do not reorder.
struct RouteRec { char cs[10]; char org[5]; char dst[5]; char air[28]; };
static_assert(sizeof(RouteRec) == 48, "/rt/tbl record layout");

struct RouteTable {
  RouteRec* recs;
  int       cap, n;
  bool      dirty;
  uint32_t  dirtySinceMs;   // first change since the last flush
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

// Due once flushMs has passed since the FIRST unflushed change. Re-arming on
// every store (v7.2.6) postponed the flush for as long as new callsigns kept
// arriving, so a busy sky never persisted anything.
bool routeFlushDue(const RouteTable& t, uint32_t nowMs, uint32_t flushMs);
void routeMarkFlushed(RouteTable& t);

// After reading n raw records from flash into t.recs: drop records with a
// field that is not NUL-terminated within its width or that fails validation,
// compact, and set t.n.
// Returns the number kept.
int  routeLoadSanitize(RouteTable& t, int nRead);

// R2-C8: the flush could not be written (open failed, short write). The table
// stays dirty and is due again retryMs from now, instead of being marked
// clean and waiting for an unrelated store to dirty it again.
void routeFlushFailed(RouteTable& t, uint32_t nowMs, uint32_t flushMs, uint32_t retryMs);

// S9: adsbdb's answer held to the cache's alphabets before it is stored or
// shown: an airport that is not "" or [A-Z0-9]{3,4} becomes "" (unknown), and
// the airline keeps only textFreeClean's printable set.
void routeCleanResult(const char* org, const char* dst, const char* air,
                      char outOrg[sizeof(RouteRec::org)], char outDst[sizeof(RouteRec::dst)],
                      char outAir[sizeof(RouteRec::air)]);
