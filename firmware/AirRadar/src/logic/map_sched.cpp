// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// map_sched.cpp — see map_sched.h. Started as v7.2.6 mapLoop() verbatim;
// every departure from it is commented with the review finding it fixes.
#include "map_sched.h"
#include <math.h>
#include <string.h>

static const double   kMercLatLimit = 85.0;
static const uint32_t kRetryMs      = AR_MAP_RETRY_MS;   // gate shut / spawn failed
static const uint32_t kHealMs       = AR_MAP_HEAL_MS;
static const double   kHomeEps      = 0.01;

double mapClampLat(double lat) {
  if (lat > kMercLatLimit) return kMercLatLimit;
  if (lat < -kMercLatLimit) return -kMercLatLimit;
  return lat;
}

void mapSchedInit(MapSched& s) {
  memset(&s, 0, sizeof(s));
  s.appliedRange = -1;
  s.appliedLat = 999;
  s.appliedLon = 999;
  backoffInit(s.autoBackoff, AR_MAP_RETRY_MS, AR_MAP_BACKOFF_CAP_MS);
}

void mapSchedBootLoaded(MapSched& s, int km, double lat, double lon) {
  s.haveImage = true;
  s.generation++;
  s.appliedRange = km;
  s.appliedLat = lat;
  s.appliedLon = lon;
}

static void noteMiss(MapSched& s, int km, double lat, double lon) {
  s.missKnown = true;
  s.missKm = km;
  s.missLat = lat;
  s.missLon = lon;
}

void mapSchedBootMissed(MapSched& s, int km, double lat, double lon) {
  noteMiss(s, km, lat, lon);
}

void mapSchedBootDeferred(MapSched& s) {
  s.openDeferred = true;
}

// Flash load of the wanted range, unless the same load already missed for
// the same range and place and nothing has been written since (M2/L1).
static MapLoad loadFront(MapSched& s, const MapEnv& env, MapPort& port) {
  if (s.missKnown && s.missKm == env.rangeKm && s.missLat == env.homeLat &&
      s.missLon == env.homeLon)
    return MAPL_MISS;
  const MapLoad got = port.cacheLoadFront(env.rangeKm);
  if (got == MAPL_MISS) noteMiss(s, env.rangeKm, env.homeLat, env.homeLon);
  else s.missKnown = false;
  return got;
}

// Explicit: fetches on the next pass whatever the backoff says. Its outcome
// still feeds the backoff, so pressing the range button cannot start a storm
// either -- each press is one fetch.
void mapSchedRequestRefresh(MapSched& s) {
  s.refreshWanted = true;
  s.retryArmed = false;
}

// A new home makes every earlier failure irrelevant (different tiles) and is
// the "settings change" the review asked the backoff to reset on.
static void noteHome(MapSched& s, const MapEnv& env) {
  if (s.keyed && s.keyLat == env.homeLat && s.keyLon == env.homeLon) return;
  s.keyed = true;
  s.keyLat = env.homeLat;
  s.keyLon = env.homeLon;
  s.knownCached = 0;
  backoffReset(s.autoBackoff);
}

static int stepIndex(int km) {
  static const int steps[] = AR_RANGE_STEPS;
  // kMapRangeSteps is a literal so the header stays plain; these keep it
  // honest (R2-C8). A fifth range would otherwise index past steps[] and past
  // the uint8_t knownCached bitmask without a word from the compiler.
  static_assert(sizeof(steps) / sizeof(steps[0]) == (size_t)kMapRangeSteps,
                "kMapRangeSteps must equal the number of AR_RANGE_STEPS entries");
  static_assert(kMapRangeSteps <= 8, "knownCached is a uint8_t bitmask");
  for (int i = 0; i < kMapRangeSteps; i++)
    if (steps[i] == km) return i;
  return -1;
}

static void noteCached(MapSched& s, int km) {
  const int i = stepIndex(km);
  if (i >= 0) s.knownCached |= (uint8_t)(1u << i);
}

// Is any range other than the shown one not yet known to be on flash? Only
// then can the prefetch spawn, so only then is the two-task cap asked.
static bool prefetchPending(const MapSched& s, const MapEnv& env) {
  static const int steps[] = AR_RANGE_STEPS;
  for (int km : steps) {
    if (km == env.rangeKm) continue;
    const int i = stepIndex(km);
    if (i < 0 || !(s.knownCached & (1u << i))) return true;
  }
  return false;
}

static bool queueWrite(MapSched& s, MapPort& port, int km, MapBuf src) {
  if (!port.cacheQueueWrite(km, src)) return false;
  s.writeBusy = true;
  s.writeKm = km;
  return true;
}

static void showFromCache(MapSched& s, const MapEnv& env) {
  s.haveImage = true;
  s.generation++;
  s.appliedRange = env.rangeKm;
  s.appliedLat = env.homeLat;
  s.appliedLon = env.homeLon;
}

// The boot open mapBegin() skipped during the first run. A miss fetches at
// once rather than on the heal timer, which counts from boot and may not have
// run yet: HIL wants "[map] fetch" within 5 s of "[firstrun] done".
static void openDeferred(MapSched& s, const MapEnv& env, MapPort& port) {
  s.openDeferred = false;
  if (env.fsOk) {
    if (port.cacheOpen(env.rangeKm) != MAPL_MISS) {
      mapSchedBootLoaded(s, env.rangeKm, env.homeLat, env.homeLon);
      // The map asked for is on screen: settle any refresh set during the
      // run, as 2c does for its own hit. Left set, 2c re-read the same file
      // in this pass and repainted the map twice (security review LOW-1).
      s.refreshWanted = false;
      s.retryArmed = false;
      return;
    }
    mapSchedBootMissed(s, env.rangeKm, env.homeLat, env.homeLon);
  }
  mapSchedRequestRefresh(s);
}

void mapSchedStep(MapSched& s, const MapEnv& env, uint32_t nowMs, MapPort& port) {
  // Owner decision (v7.3.0 RC5 first install): no map until setup is done.
  // Nothing below runs -- no spawn, no flash load, no key check (so no wipe),
  // no write. A refresh asked for meanwhile (Wi-Fi joined, location saved)
  // stays wanted and runs on the first pass after the run ends. Nothing can
  // be in flight here: the first run is only ever entered at boot.
  if (!env.setupDone) return;
  if (s.openDeferred) openDeferred(s, env, port);
  noteHome(s, env);
  const MapWrite w = port.cachePump();
  if (w == MAPW_DONE_OK || w == MAPW_DONE_FAIL) s.writeBusy = false;
  if (w == MAPW_DONE_OK) {
    noteCached(s, s.writeKm);
    s.missKnown = false;                   // a file changed: any miss may be stale
  }
  // C1: flash said no. Every further prefetch would download 15 tiles only for
  // the write to fail again, so stop prefetching for this boot. The shown
  // range still fetches normally; it just is not cached.
  if (w == MAPW_DONE_FAIL) s.prefetchOff = true;

  // 1) Publish a finished stitch.
  if (port.taskStitched() && !port.taskInFlight()) {
    port.taskClear();
    backoffReset(s.autoBackoff);           // the CDN answered: forget failures
    if (s.job.cacheOnly) {
      // Prefetched for the cache only -- persist it, leave the display alone.
      // The file is named from the job that produced these pixels (C2).
      if (!queueWrite(s, port, s.job.rangeKm, MAP_BUF_BACK))
        s.prefetchOff = true;              // C1: same as a failed write
    } else {
      port.swapBuffers();
      s.haveImage = true;
      s.generation++;
      s.appliedRange = s.job.rangeKm;
      s.appliedLat = s.job.lat;
      s.appliedLon = s.job.lon;
      queueWrite(s, port, s.appliedRange, MAP_BUF_FRONT);
    }
  }

  // 1b) Self-heal: if the shown map doesn't match the current settings (range
  //     cycled, location moved, or an earlier fetch died), quietly re-request.
  //     Flash first: a cached range needs no tiles, no TLS and no heap.
  if (env.mapEn && env.wifiUp && !port.taskInFlight() && !port.taskStitched() &&
      !s.refreshWanted && (int32_t)(nowMs - s.lastHealMs) > (int32_t)kHealMs) {
    const bool sameHome = fabs(s.appliedLat - env.homeLat) <= kHomeEps &&
                          fabs(s.appliedLon - env.homeLon) <= kHomeEps;
    const bool mismatch = !s.haveImage || s.appliedRange != env.rangeKm || !sameHome;
    if (mismatch) {
      s.lastHealMs = nowMs;
      const MapLoad got = (sameHome && !s.writeBusy) ? loadFront(s, env, port) : MAPL_MISS;
      if (got != MAPL_MISS) {
        showFromCache(s, env);
      } else if (backoffReady(s.autoBackoff, nowMs)) {
        // C1: v7.2.6 re-armed a fetch here every 15 s however often the last
        // one had failed -- ~40 TLS tasks in 10 min with the CDN down.
        s.refreshWanted = true;
      }
    }
  }

  // 2) Failure. Every failure, prefetch or not, extends the shared backoff;
  //    a failed DISPLAY fetch is retried when it expires (the first wait is the
  //    old fixed 30 s). A failed prefetch just waits -- nothing is missing.
  if (port.taskFailed() && !port.taskInFlight()) {
    port.taskClear();
    backoffFail(s.autoBackoff, nowMs);
    if (!s.job.cacheOnly) {
      s.retryArmed = true;
      s.retryAtMs = s.autoBackoff.untilMs;
    }
  }
  if (s.retryArmed && (int32_t)(nowMs - s.retryAtMs) >= 0) {
    s.retryArmed = false;
    s.refreshWanted = true;
  }

  // 2b) Prefetch the other ranges for the cache. C1: v7.2.6 had no notion of
  //     the previous prefetch having failed, so with the CDN down it spawned
  //     the next one on the very next loop pass (40 TLS tasks a minute).
  //     Rule 45: the two-task cap is asked only while some range is not yet
  //     known to be cached (a spawn may be next), and before the TLS gate. A
  //     deferral changes nothing here: no backoff, no flash read, and the
  //     next pass asks again.
  if (!s.refreshWanted && !s.retryArmed && !s.prefetchOff &&
      backoffReady(s.autoBackoff, nowMs) &&
      !port.taskInFlight() && !port.taskStitched() && !s.writeBusy &&
      env.fsOk && env.mapEn && env.wifiUp && s.haveImage &&
      s.appliedRange == env.rangeKm && prefetchPending(s, env) &&
      port.spawnAllowed() && port.tlsGateOpen()) {
    static const int steps[] = AR_RANGE_STEPS;
    for (int km : steps) {
      if (km == env.rangeKm) continue;
      const int i = stepIndex(km);
      if (i >= 0 && (s.knownCached & (1u << i))) continue;
      if (port.cacheHas(km)) { noteCached(s, km); continue; }
      // Clamped like the display fetch (v7.2.6 forgot here, C11): the trailer
      // records this latitude, and a polar home must match its own cache.
      s.job.lat = mapClampLat(env.homeLat);
      s.job.lon = env.homeLon;
      s.job.rangeKm = km;
      s.job.cacheOnly = true;
      // A failed spawn is a heap too fragmented for a 12 KB stack. Retrying
      // it on the next pass was a spawn-fail storm at loop rate (rule 11).
      if (!port.spawnFetch(s.job)) backoffFail(s.autoBackoff, nowMs);
      break;
    }
  }

  // 2c) Refresh: flash FIRST. A cached range needs no tiles, no TLS and no
  //     Wi-Fi, so the range button changes the map instantly even with the
  //     gate shut.
  //     R3-C3: the KEY check runs on every such refresh. It is a compare (it
  //     wipes only on a real move); skipping it after a sub-kHomeEps move
  //     left /mp/key naming the old home, so the next boot wiped every file,
  //     the newly verified one included.
  const bool canLoad = s.refreshWanted && !port.taskInFlight() && !port.taskStitched() &&
                       !s.writeBusy && env.mapEn && env.fsOk;
  if (canLoad) {
    port.cacheValidateKey();
    if (loadFront(s, env, port) != MAPL_MISS) {
      s.refreshWanted = false;
      s.retryArmed = false;
      showFromCache(s, env);
      return;
    }
  }

  // 3) Spawn at most one fetch. !taskStitched: a finished stitch owns the
  //    back buffer until it is published. !writeBusy (C11): a prefetch's
  //    write reads BACK over many passes, and the task resamples into BACK.
  if (s.refreshWanted && !port.taskInFlight() && !port.taskStitched() && !s.writeBusy &&
      env.mapEn && env.wifiUp) {
    // Rule 45: the two-task cap. Deferred is not failed: the want stays, and
    //  the next pass re-checks the cache from RAM (the miss is known, so no
    //  flash) and asks again.
    if (!port.spawnAllowed()) return;
    // Gate in loop context (rule 11): clearing the want flag and arming a
    // quiet retry is what stops the heap being re-tested every pass.
    if (!port.tlsGateOpen()) {
      s.refreshWanted = false;
      s.retryArmed = true;
      s.retryAtMs = nowMs + kRetryMs;
      return;
    }
    s.refreshWanted = false;
    s.job.lat = mapClampLat(env.homeLat);
    s.job.lon = env.homeLon;
    s.job.rangeKm = env.rangeKm;
    s.job.cacheOnly = false;
    // A delayed retry, not refreshWanted: re-wanting on the next pass turned a
    // heap too fragmented for a 12 KB stack into a spawn-fail storm.
    if (!port.spawnFetch(s.job)) {
      s.retryArmed = true;
      s.retryAtMs = nowMs + kRetryMs;
    }
  }
}

MapCredit mapSchedCredit(const MapSched& s) {
  return s.haveImage ? MAPCR_PROVIDER : MAPCR_NONE;
}

