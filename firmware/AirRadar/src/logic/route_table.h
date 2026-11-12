// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// route_table.h — the callsign -> route cache, as plain data. RAM only.
//
// Threading (security review C6): this table is LOOP-CONTEXT ONLY. The route
// task used to call routeStore() itself, on core 0, with no lock -- memmove of
// 191 records, n++ before the record was written -- while loop() matched
// against it. A torn record could attach another flight's origin to a
// callsign. The task now posts its answer through the g_routeRes* slot like
// every other result, and enrichApplyRoute() (loop) is the only writer. There
// is no lock because there is no second thread.
//
// v7.3.0 (option B): no longer mirrored to /rt/tbl. Every FATFS write is a
// whole-screen shake (rule 22), and no flush schedule made that acceptable, so
// the table lives for one boot and routes are fetched again as aircraft
// appear, under the route walk's own rate limit.
#pragma once
#include <stddef.h>
#include <stdint.h>

// One cached route. Up to v7.3.0 rc4 this was also the raw /rt/tbl record
// (no header), and those files are still on upgraded partitions as dead
// bytes: a future persistent tier must use a new path or a keyed header
// (rule 24), or an old file loads as valid-looking records.
struct RouteRec { char cs[10]; char org[5]; char dst[5]; char air[28]; };
static_assert(sizeof(RouteRec) == 48, "192 records must stay ~9 KB of PSRAM");

struct RouteTable {
  RouteRec* recs;
  int       cap, n;
};

void routeTableInit(RouteTable& t, RouteRec* storage, int cap);

// THE cache key for a callsign: [A-Za-z0-9] only, upper-cased, at most 9
// characters; "" when nothing is left. Lookup and store both use it -- they
// used to use two different keys, so any callsign with a non-alphanumeric
// character never hit the cache.
void routeKeyFromCallsign(const char* callsign, char out[sizeof(RouteRec::cs)]);

int  routeFind(const RouteTable& t, const char* key);   // -1 if absent

// Insert or update; evicts the oldest when full. Refuses a record that
// routeCleanResult() could not have produced (S9). Returns true only if the
// table actually changed: re-storing an identical record is a no-op.
bool routeStore(RouteTable& t, const char* key, const char* org, const char* dst,
                const char* air);

// S9: adsbdb's answer held to the cache's alphabets before it is stored or
// shown: an airport that is not "" or [A-Z0-9]{3,4} becomes "" (unknown), and
// the airline keeps only textFreeClean's printable set.
void routeCleanResult(const char* org, const char* dst, const char* air,
                      char outOrg[sizeof(RouteRec::org)], char outDst[sizeof(RouteRec::dst)],
                      char outAir[sizeof(RouteRec::air)]);
