// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// map_sched.h — the base-map fetch/cache scheduler, extracted from mapLoop().
//
// Why it lives here: every decision about WHEN to spawn a TLS fetch task,
// which range it is for, and what to do with the pixels when it lands used to
// be static state inside net/maptiles.cpp, behind LovyanGFX and FFat includes,
// so none of it could be tested. Two bugs lived in that state for releases
// (security review C1: a prefetch respawned a TLS task on every loop pass
// while the CDN failed; C2: a stale "cache only" range wrote the wrong scale
// into /mp/r<km> for good). This file is the decision logic only. Every side
// effect -- spawning the task, flash, swapping buffers -- goes through
// MapPort, which maptiles.cpp implements and the host tests script.
//
// Loop context only, like the mapLoop() it replaces.
#pragma once
#include <stdint.h>
#include "../config.h"
#include "backoff.h"

// Everything the fetch task needs, snapshotted in loop context (threading
// contract). The task publishes nothing about WHICH job it ran: the scheduler
// remembers the job it spawned and publishes from that, never from a second
// global. That second global (s_cacheOnlyRange) was set at spawn and cleared
// only on publish, so after a failed prefetch for K it was still K when the
// user's fetch for R landed, and range-R pixels were written to /mp/rK (C2).
struct MapJob {
  double lat, lon;      // lat already clamped to the Mercator band
  int    rangeKm;
  bool   cacheOnly;     // prefetch: persist, do not show
};

// The settings and link state mapLoop() reads, captured once per pass.
struct MapEnv {
  bool   mapEn, wifiUp, fsOk;
  // The first run is over (logic/first_run: no step active). Until it is,
  // the scheduler does nothing at all: no fetch, no flash load, no write,
  // no key check and so no wipe. Owner decision after the RC5 first install,
  // where eight ~750 KB map writes (four of them for 0,0) and a wipe shook
  // the screen under the location numpad and both keyboards (rules 22/23).
  bool   setupDone;
  double homeLat, homeLon;
  int    rangeKm;
};

enum MapBuf : uint8_t { MAP_BUF_FRONT, MAP_BUF_BACK };
enum MapWrite : uint8_t { MAPW_IDLE, MAPW_BUSY, MAPW_DONE_OK, MAPW_DONE_FAIL };
// What a flash load put on screen. Only a verified file loads: a file from
// an older recipe, or with no trailer, is a MISS (logic/cache_rec).
enum MapLoad : uint8_t { MAPL_MISS, MAPL_OK };

class MapPort {
 public:
  virtual ~MapPort() {}
  // The fetch task's volatile flags. The task sets stitched OR failed, THEN
  // clears in-flight, so a caller that sees !inFlight sees the final flags.
  virtual bool taskInFlight() = 0;
  virtual bool taskStitched() = 0;
  virtual bool taskFailed() = 0;
  virtual void taskClear() = 0;              // clears stitched and failed
  virtual bool spawnFetch(const MapJob& job) = 0;   // false: spawn failed
  // Rule 45, logic/net_cap: may a network task start now (at most the feeder
  // plus one other)? false is a deferral, not a failure: no backoff, no retry
  // timer, the want stays and the next pass asks again. Asked only when a
  // spawn is genuinely next, so every false is a real deferred spawn.
  virtual bool spawnAllowed() = 0;
  virtual bool tlsGateOpen() = 0;
  virtual bool cacheHas(int km) = 0;         // verified files only
  virtual MapLoad cacheLoadFront(int km) = 0;   // cached range -> FRONT buffer
  // The boot open mapBegin() skips while the first run is active: settle
  // /mp/key (wipe and re-key if it names another place, or none) and load
  // `km` into FRONT. Called once, on the first pass after setup is done.
  virtual MapLoad cacheOpen(int km) = 0;
  virtual void cacheValidateKey() = 0;       // wipe + re-key if home moved
  virtual bool cacheQueueWrite(int km, MapBuf src) = 0;   // false: not queued
  virtual MapWrite cachePump() = 0;          // one chunk; DONE_* exactly once
  virtual void swapBuffers() = 0;            // back becomes front
};

static const int kMapRangeSteps = 4;         // entries in AR_RANGE_STEPS

struct MapSched {
  // what the FRONT buffer depicts
  bool     haveImage;
  uint32_t generation;
  int      appliedRange;
  double   appliedLat, appliedLon;
  // The job most recently spawned. Its cacheOnly/rangeKm decide what a
  // finished stitch IS -- there is deliberately no second global for it (C2).
  MapJob   job;
  bool     writeBusy;
  // refresh / retry
  bool     refreshWanted, retryArmed;
  uint32_t retryAtMs, lastHealMs;
  // C1: one backoff for every automatic fetch, and a per-boot stop on the
  // prefetch once flash has refused a write (FATFS full: cacheHas() would
  // stay false and the same 15 tiles would be downloaded forever).
  Backoff  autoBackoff;
  bool     prefetchOff;
  bool     keyed;                 // keyLat/keyLon hold the home last seen
  double   keyLat, keyLon;
  // C11: ranges known to be on flash for this home (bit i = AR_RANGE_STEPS[i]),
  // so the prefetch pass stops asking flash -- an FFat.open each -- four times
  // per loop pass once everything is cached. Positive answers only; cleared
  // when the home moves (the cache is re-keyed and wiped).
  uint8_t  knownCached;
  int      writeKm;               // range of the write in progress
  // Review M2/L1: the last flash load that MISSED, as {range, place}. A miss
  // is an absent or rejected file, and only this scheduler's own writes can
  // change that, so the same load is not tried again until the range or the
  // place differs or a write completes. Without it a pending refresh with
  // no Wi-Fi reopened, read and logged a rejected file on every loop pass,
  // and a heal that missed loaded the same file twice in one pass.
  bool     missKnown;
  int      missKm;
  double   missLat, missLon;
  // mapBegin() ran during the first run, so it opened nothing on flash: no
  // key plan, no boot load. The first pass with setupDone does both.
  bool     openDeferred;
};

// The Mercator band the tile maths is valid in. Every job's latitude, and
// the cache trailer's, goes through this one clamp.
double mapClampLat(double lat);

void mapSchedInit(MapSched& s);
// A verified cache hit in mapBegin() put `km` on screen before the first pass.
void mapSchedBootLoaded(MapSched& s, int km, double lat, double lon);
// mapBegin()'s load of `km` missed (absent or rejected): not asked again.
void mapSchedBootMissed(MapSched& s, int km, double lat, double lon);
// mapBegin() during the first run: flash untouched; opened after setup.
void mapSchedBootDeferred(MapSched& s);
// mapRequestRefresh(): range button, location edit.
void mapSchedRequestRefresh(MapSched& s);
void mapSchedStep(MapSched& s, const MapEnv& env, uint32_t nowMs, MapPort& port);

// Whose credit the panel owes for the FRONT image (code review C-L1).
// PROVIDER: verified pixels of the current recipe, from the configured
// provider (AR_TILE_ATTRIB_SHORT under the scope). NONE: nothing on screen.
// Only verified pixels are ever drawn, so there is no third owner.
enum MapCredit : uint8_t { MAPCR_NONE, MAPCR_PROVIDER };
MapCredit mapSchedCredit(const MapSched& s);

