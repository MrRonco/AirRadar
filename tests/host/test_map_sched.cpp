// Host tests for logic/map_sched: the base-map scheduler extracted from
// mapLoop(). The fake port models the fetch task's lifetime, what each of the
// two PSRAM buffers depicts, and the files on flash, so every test can ask the
// questions the code review asked: how many TLS tasks were spawned, and does
// file r<K> hold the pixels of range K?
#include <map>
#include <set>
#include <vector>
#include "minitest.h"
#include "logic/map_sched.h"

namespace {

struct Write { int fileKm; int pixelsKm; };

struct FakePort : MapPort {
  // scripting
  bool     cdnUp = false;          // task outcome
  bool     writeFails = false;     // cache write outcome
  bool     gateOpen = true;
  bool     spawnFails = false;     // heap too fragmented for a 12 KB stack
  uint32_t taskMs = 1500;          // reviewer's simulation used 1.5 s
  int      pumpPasses = 1;         // passes a queued write takes
  uint32_t now = 0;
  // observed
  int spawns = 0, cacheHasCalls = 0, loads = 0;
  std::vector<MapJob> jobs;
  std::vector<Write> writes;       // completed writes only
  std::set<int> files;             // ranges on flash (complete files)
  // Files on flash that net/maptiles' cacheClassify rejects: a v7.2.x file
  // with no trailer, or an older recipe's. Never loaded, never deleted;
  // a write of that range overwrites one in place.
  std::set<int> staleFiles;
  int staleOpens = 0;               // loads that found one and refused it
  int loadCalls = 0;                // every cacheLoadFront, hit or miss
  // model
  bool inFlight = false, stitched = false, failed = false;
  uint32_t doneAt = 0;
  MapJob running = {};
  int frontKm = 0, backKm = 0;     // which range each buffer depicts (0 = none)
  bool writing = false;
  int wrKm = 0, wrLeft = 0;
  MapBuf wrSrc = MAP_BUF_FRONT;
  bool backTouchedWhileWriting = false, frontTouchedWhileWriting = false;

  void advance() {
    if (inFlight && now >= doneAt) {
      if (cdnUp) {
        if (writing && wrSrc == MAP_BUF_BACK) backTouchedWhileWriting = true;
        backKm = running.rangeKm;  // the task resamples into BACK
        stitched = true;
      } else {
        failed = true;
      }
      inFlight = false;
    }
  }
  bool taskInFlight() override { return inFlight; }
  bool taskStitched() override { return stitched; }
  bool taskFailed() override { return failed; }
  void taskClear() override { stitched = failed = false; }
  bool spawnFetch(const MapJob& job) override {
    spawns++;
    jobs.push_back(job);
    if (spawnFails) return false;
    running = job;
    inFlight = true;
    doneAt = now + taskMs;
    return true;
  }
  bool tlsGateOpen() override { return gateOpen && !inFlight; }
  // Rule 45: the two-task cap, scripted. capAsks counts every question.
  bool capOpen = true;
  int  capAsks = 0;
  bool spawnAllowed() override { capAsks++; return capOpen; }
  bool cacheHas(int km) override { cacheHasCalls++; return files.count(km) != 0; }
  MapLoad cacheLoadFront(int km) override {
    loadCalls++;
    if (!files.count(km)) {
      staleOpens += staleFiles.count(km) != 0;
      return MAPL_MISS;
    }
    if (writing && wrSrc == MAP_BUF_FRONT) frontTouchedWhileWriting = true;
    loads++;
    frontKm = km;
    return MAPL_OK;
  }
  // R3-C3: modelled like net/maptiles' cacheValidateKey -- the key names the
  // home the files were built for; a move wipes them and re-keys.
  double homeLat = 12.0, homeLon = 34.0;   // what g_set says now (env's)
  double keyLat = 12.0, keyLon = 34.0;     // what /mp/key says
  int validateCalls = 0, wipes = 0;
  void cacheValidateKey() override {
    validateCalls++;
    if (keyLat == homeLat && keyLon == homeLon) return;
    files.clear();
    staleFiles.clear();
    wipes++;
    keyLat = homeLat;
    keyLon = homeLon;
  }
  // The boot open (mapBegin(), or the first pass after the first run): the
  // key plan, modelled like net/maptiles -- a key naming another place, or
  // none (keyLat 999: an erased partition), wipes and re-keys -- then a load.
  int opens = 0;
  MapLoad cacheOpen(int km) override {
    opens++;
    if (keyLat != homeLat || keyLon != homeLon) {
      files.clear();
      staleFiles.clear();
      wipes++;
      keyLat = homeLat;
      keyLon = homeLon;
    }
    return cacheLoadFront(km);
  }
  int queued = 0;                  // cacheQueueWrite calls, accepted or not
  bool cacheQueueWrite(int km, MapBuf src) override {
    queued++;
    if (writing) return false;
    writing = true;
    wrKm = km;
    wrSrc = src;
    wrLeft = pumpPasses;
    return true;
  }
  MapWrite cachePump() override {
    if (!writing) return MAPW_IDLE;
    if (--wrLeft > 0) return MAPW_BUSY;
    writing = false;
    if (writeFails) return MAPW_DONE_FAIL;
    writes.push_back({wrKm, wrSrc == MAP_BUF_FRONT ? frontKm : backKm});
    files.insert(wrKm);
    staleFiles.erase(wrKm);        // overwritten in place, now verified
    return MAPW_DONE_OK;
  }
  void swapBuffers() override {
    const int t = frontKm;
    frontKm = backKm;
    backKm = t;
  }
};

MapEnv env(int rangeKm) {
  MapEnv e;
  e.mapEn = true;
  e.wifiUp = true;
  e.fsOk = true;
  e.homeLat = 12.0;      // synthetic, nowhere in particular
  e.homeLon = 34.0;
  e.rangeKm = rangeKm;
  e.setupDone = true;
  return e;
}

// Run the scheduler from port.now until untilMs, one pass every stepMs.
void run(MapSched& s, FakePort& p, const MapEnv& e, uint32_t untilMs, uint32_t stepMs = 10) {
  for (; p.now < untilMs; p.now += stepMs) {
    p.advance();
    mapSchedStep(s, e, p.now, p);
  }
}

// The state the C1 scenario starts from: range 100 on flash and on screen.
void bootWithCurrentCached(MapSched& s, FakePort& p, const MapEnv& e) {
  mapSchedInit(s);
  p.files.insert(e.rangeKm);
  p.frontKm = e.rangeKm;
  mapSchedBootLoaded(s, e.rangeKm, e.homeLat, e.homeLon);
}

}  // namespace

// C1, the reviewer's scenario A, verbatim: CDN unreachable, only the current
// range cached, 60 s of loop passes. v7.2.6 spawned 40 TLS tasks.
TEST(map_prefetch_cdn_down_60s_spawns_bounded) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 60000);
  std::printf("    C1 scenario A: %d spawns in 60 s\n", p.spawns);
  CHECK(p.spawns >= 1);                 // it does still try
  CHECK(p.spawns <= 3);
  for (const MapJob& j : p.jobs) CHECK(j.cacheOnly);
}

// The same outage for a whole day: the backoff must keep doubling up to its
// cap rather than settle into a fixed fast cadence.
TEST(map_prefetch_cdn_down_24h_spawns_bounded) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 24u * 3600u * 1000u, 250);
  std::printf("    CDN down 24 h: %d spawns\n", p.spawns);
  // 30 s doubling to a 1 h cap: ~8 attempts to reach the cap, then ~23.
  CHECK(p.spawns <= 35);
  CHECK(p.spawns >= 20);                // capped, not given up for good
}

// After the outage the prefetch resumes and fills every range.
TEST(map_prefetch_recovers_after_outage) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 10u * 60u * 1000u);      // 10 min down
  const int during = p.spawns;
  p.cdnUp = true;
  run(s, p, e, 3u * 3600u * 1000u, 100);
  CHECK_EQ((int)p.files.size(), 4);
  // Once everything is cached nothing else is fetched: 3 successful
  // prefetches plus at most one in-flight failure when the CDN came back.
  CHECK(p.spawns - during <= 4);
}

// A cache write that fails (FATFS full) left cacheHas() false forever, so
// v7.2.6 re-downloaded 15 tiles on every pass. One failure must stop it.
TEST(map_prefetch_write_failure_stops_refetch) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  p.writeFails = true;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 10u * 60u * 1000u);
  std::printf("    write failing 10 min: %d spawns\n", p.spawns);
  CHECK_EQ(p.spawns, 1);
}

// No image at all and the CDN down: self-heal re-armed a fetch every 15 s.
TEST(map_selfheal_cdn_down_backs_off) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  mapSchedInit(s);
  run(s, p, e, 10u * 60u * 1000u);
  std::printf("    self-heal, CDN down 10 min: %d spawns\n", p.spawns);
  // 30, 60, 120, 240 s: about 5 attempts in 10 min (v7.2.6: about 40).
  CHECK(p.spawns >= 2);
  CHECK(p.spawns <= 6);
}

// A user's range press is not automatic: it fetches at once even while the
// automatic paths are backing off.
TEST(map_explicit_refresh_bypasses_backoff) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  mapSchedInit(s);
  run(s, p, e, 5u * 60u * 1000u);
  const int before = p.spawns;
  e.rangeKm = 150;
  mapSchedRequestRefresh(s);
  p.cdnUp = true;
  run(s, p, e, p.now + 20);
  CHECK_EQ(p.spawns, before + 1);
  CHECK_EQ(p.jobs.back().rangeKm, 150);
  CHECK(!p.jobs.back().cacheOnly);
}

// A shut TLS gate is not a CDN failure: no task is spawned at all, and the
// scheduler comes back on its own once the gate opens.
TEST(map_gate_shut_spawns_nothing) {
  MapSched s;
  FakePort p;
  p.gateOpen = false;
  p.cdnUp = true;
  const MapEnv e = env(100);
  mapSchedInit(s);
  run(s, p, e, 5u * 60u * 1000u);
  CHECK_EQ(p.spawns, 0);
  p.gateOpen = true;
  run(s, p, e, p.now + 60000);
  CHECK(p.spawns >= 1);
  CHECK(s.haveImage);
  CHECK_EQ(p.frontKm, 100);
}

// C2, the reviewer's scenario B: the user changes range while a prefetch is
// failing. v7.2.6 kept the stale s_cacheOnlyRange, treated the user's fetch
// as cache-only and wrote range-150 pixels into /mp/r50 -- permanently,
// because cacheHas(50) was then true and the recipe key does not cover range.
TEST(map_range_change_during_prefetch_never_cross_writes) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  while (!p.inFlight) {                 // first prefetch is now in flight
    p.now += 10;
    p.advance();
    mapSchedStep(s, e, p.now, p);
  }
  CHECK(p.jobs.back().cacheOnly);
  const int prefetchKm = p.jobs.back().rangeKm;
  e.rangeKm = 150;                      // user presses the range button
  mapSchedRequestRefresh(s);
  run(s, p, e, p.now + 1600);           // the in-flight prefetch fails
  p.cdnUp = true;                       // later fetches succeed
  run(s, p, e, p.now + 3u * 3600u * 1000u, 100);
  std::printf("    prefetch r%d failed; writes:", prefetchKm);
  for (const Write& w : p.writes) std::printf(" file r%d <- r%d", w.fileKm, w.pixelsKm);
  std::printf("\n");
  CHECK(!p.writes.empty());
  for (const Write& w : p.writes) CHECK_EQ(w.fileKm, w.pixelsKm);
  CHECK_EQ(p.frontKm, 150);             // and the screen shows what was asked
  CHECK_EQ(s.appliedRange, 150);
}

// The fake's own invariant, for every scenario above: a published map's
// pixels match the range the scheduler believes it shows.
TEST(map_shown_range_matches_pixels) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  MapEnv e = env(50);
  mapSchedInit(s);
  run(s, p, e, 20000);
  CHECK_EQ(p.frontKm, 50);
  CHECK_EQ(s.appliedRange, 50);
  e.rangeKm = 250;
  mapSchedRequestRefresh(s);
  run(s, p, e, p.now + 5000);
  CHECK_EQ(p.frontKm, 250);
  CHECK_EQ(s.appliedRange, 250);
}

// xTaskCreate failing (fragmented internal heap) is the rule 11 case: the
// prefetch must not retry the spawn on every loop pass.
TEST(map_prefetch_spawn_failure_backs_off) {
  MapSched s;
  FakePort p;
  p.spawnFails = true;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 60000);
  std::printf("    prefetch spawn failing 60 s: %d attempts\n", p.spawns);
  CHECK(p.spawns <= 3);
}

// A polar home: the display fetch clamped its latitude to the Mercator band
// but the prefetch did not (C11), so the two disagreed about where the map
// was -- and the cache trailer records that latitude.
TEST(map_polar_home_jobs_clamped) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  MapEnv e = env(100);
  e.homeLat = 89.5;
  mapSchedInit(s);
  run(s, p, e, 3u * 3600u * 1000u, 100);
  CHECK(p.jobs.size() >= 4);
  for (const MapJob& j : p.jobs) CHECK(j.lat == 85.0);
  CHECK(mapClampLat(-91.0) == -85.0);
  CHECK(mapClampLat(12.5) == 12.5);
}

// C11 (a): a prefetch's cache write reads the BACK buffer over many loop
// passes. A range change in that window spawned a fetch that resampled into
// BACK under the write, so the cached file mixed two maps. Step 3 now waits
// for the write like 2b and 2c do.
TEST(map_spawn_waits_for_back_buffer_write) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  p.cdnUp = true;
  p.pumpPasses = 400;                   // ~4 s of chunked writing
  run(s, p, e, 1600);                   // the 50 km prefetch lands at 1.5 s
  CHECK(p.writing);
  CHECK(p.wrSrc == MAP_BUF_BACK);
  e.rangeKm = 150;                      // the user presses the range button
  mapSchedRequestRefresh(s);
  run(s, p, e, 12000);
  CHECK(!p.backTouchedWhileWriting);
  for (const Write& w : p.writes) CHECK_EQ(w.fileKm, w.pixelsKm);
  CHECK_EQ(p.frontKm, 150);             // and the user still gets the map
}

// C11 (b): with every range cached, 2b asked flash (an FFat.open) four times
// per loop pass -- several hundred times a second.
TEST(map_prefetch_does_not_poll_flash_when_all_cached) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  static const int steps[] = AR_RANGE_STEPS;
  for (int km : steps) p.files.insert(km);
  run(s, p, e, 10000);
  std::printf("    all cached, 10 s: %d cacheHas calls\n", p.cacheHasCalls);
  CHECK(p.cacheHasCalls <= kMapRangeSteps);
  CHECK_EQ(p.spawns, 0);
}

// ---- v7.3.0: an older map on flash is never drawn ----
// The kept-map half of R2-C1 is gone (no pre-7.3.0 build is in use): a file
// cacheClassify rejects is a miss, and the ordinary fetch replaces it.

static int displayFetches(const FakePort& p, int km) {
  int n = 0;
  for (const MapJob& j : p.jobs) n += (!j.cacheOnly && j.rangeKm == km);
  return n;
}

// The upgrade: all four ranges on flash from an older recipe. mapBegin()'s
// boot load misses (nothing is shown, mapSchedBootLoaded is not called), and
// through half an hour of provider failures nothing touches flash -- no
// write, no wipe -- and no credit is drawn, because there is no map. Once
// the provider answers, every range is overwritten in place, each file
// holding its own range's pixels, and the cache is never wiped.
TEST(map_upgrade_old_files_not_drawn_then_replaced_in_place) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  mapSchedInit(s);
  p.staleFiles = {50, 100, 150, 250};
  CHECK_EQ((int)p.cacheLoadFront(100), (int)MAPL_MISS);   // what mapBegin() sees
  mapSchedBootMissed(s, 100, e.homeLat, e.homeLon);       // ...and tells the scheduler
  run(s, p, e, 30 * 60000, 50);
  CHECK(p.spawns >= 1);
  // Review M2/L1: that one boot open is the only one. Nothing a failed fetch
  // does can change what the file holds, so it is never reopened.
  CHECK_EQ(p.staleOpens, 1);
  CHECK_EQ(p.loadCalls, 1);
  CHECK_EQ(p.loads, 0);
  CHECK(p.writes.empty());
  CHECK_EQ(p.wipes, 0);
  CHECK_EQ((int)p.staleFiles.size(), 4);
  CHECK(!s.haveImage);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_NONE);
  p.jobs.clear();                                // count from here on
  p.cdnUp = true;
  run(s, p, e, p.now + 2 * 3600000u, 50);        // within the 1 h backoff cap
  CHECK(p.staleFiles.empty());
  CHECK_EQ((int)p.files.size(), 4);
  for (const Write& w : p.writes) CHECK_EQ(w.fileKm, w.pixelsKm);
  CHECK_EQ(p.wipes, 0);
  CHECK_EQ(p.frontKm, 100);
  CHECK(s.haveImage);
  CHECK_EQ(displayFetches(p, 100), 1);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_PROVIDER);
  CHECK_EQ(p.staleOpens, 1);                     // fetches replace, never reload
}

// A range change onto an old file, offline: the old file is not drawn. The
// verified map of the previous range stays up until the new range is fetched.
TEST(map_range_change_onto_old_file_fetches_instead) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  p.staleFiles = {50};
  e.rangeKm = 50;
  e.wifiUp = false;
  mapSchedRequestRefresh(s);
  run(s, p, e, 2000);
  CHECK_EQ(p.frontKm, 100);
  CHECK_EQ(s.appliedRange, 100);
  CHECK_EQ(p.loads, 0);
  // Review M2: 200 passes with the refresh pending and no Wi-Fi to fetch on.
  // The old file is opened ONCE; reopening it could not change the answer.
  CHECK_EQ(p.staleOpens, 1);
  CHECK_EQ(p.loadCalls, 1);
  CHECK_EQ(p.spawns, 0);
  // Wi-Fi coming up is a cue to fetch, not to reload.
  e.wifiUp = true;
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);
  CHECK_EQ(displayFetches(p, 50), 1);
  CHECK(p.staleFiles.empty());
  CHECK(p.files.count(50) == 1);
  CHECK_EQ(p.frontKm, 50);
  CHECK_EQ(p.staleOpens, 1);
  CHECK_EQ(p.loadCalls, 1);
}

// Review L1: a self-heal that misses on flash must not load the same file a
// second time in the same pass when it hands over to the refresh. One open
// per answer, however the pass reaches it. (Heal loads only for the place on
// screen, so the map at 100 is shown and the range has moved to 50 unasked.)
TEST(map_heal_miss_loads_once_not_twice) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  p.staleFiles = {50};
  e.rangeKm = 50;
  run(s, p, e, AR_MAP_HEAL_MS + 100);            // the first heal pass, and a few more
  CHECK_EQ(p.staleOpens, 1);
  CHECK_EQ(p.loadCalls, 1);
  CHECK_EQ(p.spawns, 1);                         // it went to the network instead
}

// The remembered miss is forgotten when anything that could change the answer
// does: another range, another place, or a write landing. Here range 50 is
// old on flash, then fetched and written while online; offline again, a
// return to 50 must load the NEW file from flash, not skip it as a known miss.
TEST(map_known_miss_forgotten_on_range_place_or_write) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  p.staleFiles = {50, 150};
  e.wifiUp = false;
  e.rangeKm = 50;
  mapSchedRequestRefresh(s);
  run(s, p, e, 1000);
  CHECK_EQ(p.staleOpens, 1);
  e.rangeKm = 150;                               // another range: asked again
  mapSchedRequestRefresh(s);
  run(s, p, e, 2000);
  CHECK_EQ(p.staleOpens, 2);
  e.rangeKm = 50;                                // and back: asked again
  mapSchedRequestRefresh(s);
  run(s, p, e, 3000);
  CHECK_EQ(p.staleOpens, 3);
  e.homeLat += 0.001;                            // another place: asked again
  p.homeLat = e.homeLat;
  mapSchedRequestRefresh(s);
  run(s, p, e, 4000);
  CHECK_EQ(p.loadCalls, 4);                      // (the move wiped flash: a plain miss)
  p.staleFiles = {50, 150};                      // the new home's flash, as before
  p.files = {100};
  e.wifiUp = true;                               // online: 50 is fetched and written
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);
  CHECK(p.files.count(50) == 1);
  CHECK_EQ(p.frontKm, 50);
  const int spawnsOnline = p.spawns;
  e.wifiUp = false;                              // offline: 100, then back to 50
  e.rangeKm = 100;
  mapSchedRequestRefresh(s);
  run(s, p, e, p.now + 1000);
  CHECK_EQ(p.frontKm, 100);
  e.rangeKm = 50;
  mapSchedRequestRefresh(s);
  run(s, p, e, p.now + 1000);
  CHECK_EQ(p.frontKm, 50);                       // from flash, the written file
  CHECK_EQ(p.spawns, spawnsOnline);
}

// R3-C3: a refresh after a home move smaller than kHomeEps must still run the
// key check, or /mp/key keeps naming the old home and the next boot wipes
// every file, the newly verified one included.
TEST(map_small_home_move_still_rekeys) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  static const int steps[] = AR_RANGE_STEPS;
  for (int km : steps) p.files.insert(km);
  run(s, p, e, 60000);
  CHECK_EQ(p.wipes, 0);
  e.homeLat += 0.005;                        // ~550 m, inside kHomeEps
  p.homeLat = e.homeLat;
  mapSchedRequestRefresh(s);
  run(s, p, e, 70000);
  CHECK(p.validateCalls >= 1);
  CHECK_EQ(p.wipes, 1);
  CHECK(p.keyLat == e.homeLat);              // the key names the new home
  CHECK_EQ(p.frontKm, 100);                  // still on screen until replaced
  CHECK(s.haveImage);
  p.cdnUp = true;
  run(s, p, e, 10 * 60000);
  CHECK(displayFetches(p, 100) >= 1);
  CHECK(p.files.count(100) == 1);            // verified for the new home
  CHECK_EQ(p.wipes, 1);                      // and never wiped again
}

// C-L1: the panel credits whoever made the pixels on screen, which is now
// only ever the configured provider. No image, no credit.
TEST(map_credit_follows_the_front_image) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  mapSchedInit(s);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_NONE);
  run(s, p, e, 60000);                       // provider down: still nothing
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_NONE);
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);
  CHECK_EQ(p.frontKm, 100);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_PROVIDER);
  MapSched b;
  mapSchedInit(b);
  mapSchedBootLoaded(b, 100, e.homeLat, e.homeLon);   // a verified boot file
  CHECK_EQ((int)mapSchedCredit(b), (int)MAPCR_PROVIDER);
}

// ---- v7.3.0: no map until the first run is done (owner decision) ----
// RC5 on an erased panel, first run: Wi-Fi joined at step 1 and the map
// fetched 0,0 and wrote four ranges under the location numpad, then the
// location save wiped them and four more were written under the password
// and feeder keyboards -- eight ~750 KB writes and a wipe, 72 map stalls.

// Every way the scheduler can reach the network or flash, summed.
static int touches(const FakePort& p) {
  return p.spawns + p.opens + p.loadCalls + p.cacheHasCalls + p.validateCalls +
         p.wipes + p.queued + (int)p.writes.size();
}

// The first job spawned, or an empty one (rangeKm 0) when none was: the
// checks then fail rather than read past an empty vector.
static MapJob firstJob(const FakePort& p) {
  if (p.jobs.empty()) return MapJob{0.0, 0.0, 0, true};
  return p.jobs.front();
}

static bool anyJobAt(const FakePort& p, double lat, double lon) {
  for (const MapJob& j : p.jobs)
    if (j.lat == lat && j.lon == lon) return true;
  return false;
}

// The RC5 sequence, step by step. An erased partition: no key, no files.
// mapBegin() ran with the first run active, so it opened nothing.
static MapEnv firstRunEnv() {
  MapEnv e = env(100);
  e.setupDone = false;
  e.homeLat = 0.0;                     // AR_DEFAULT_LAT/LON: "never set"
  e.homeLon = 0.0;
  return e;
}

static void eraseFlash(FakePort& p) {
  p.keyLat = p.keyLon = 999;           // no /mp/key
  p.homeLat = p.homeLon = 0.0;
}

TEST(map_first_run_touches_neither_network_nor_flash) {
  MapSched s;
  FakePort p;
  eraseFlash(p);
  p.cdnUp = true;
  MapEnv e = firstRunEnv();
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  run(s, p, e, 30000);                 // step 1: the Wi-Fi list
  mapSchedRequestRefresh(s);           // ui_wifi: connected
  run(s, p, e, p.now + 10 * 60000);    // step 2: typing on the numpad
  e.homeLat = 12.0;                    // the location is saved...
  e.homeLon = 34.0;
  p.homeLat = 12.0;
  p.homeLon = 34.0;
  mapSchedRequestRefresh(s);           // ...applyNewLocation() asks for a map
  run(s, p, e, p.now + 10 * 60000);    // steps 3 and 4: both keyboards
  std::printf("    first run, 20 min: %d spawns, %d writes, %d wipes, %d flash calls\n",
              p.spawns, (int)p.writes.size(), p.wipes, touches(p) - p.spawns);
  CHECK_EQ(p.spawns, 0);
  CHECK_EQ(p.opens, 0);
  CHECK_EQ(p.loadCalls, 0);
  CHECK_EQ(p.cacheHasCalls, 0);
  CHECK_EQ(p.validateCalls, 0);
  CHECK_EQ(p.wipes, 0);
  CHECK_EQ(p.queued, 0);
  CHECK(p.writes.empty());
  CHECK(!s.haveImage);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_NONE);
}

// Then "[firstrun] done": the saved home is fetched on the very next pass
// (HIL: "[map] fetch" within 5 s), never 0,0, and the existing behaviour
// carries on -- the other ranges are prefetched into the cache.
TEST(map_after_first_run_fetches_saved_home_at_once) {
  MapSched s;
  FakePort p;
  eraseFlash(p);
  p.cdnUp = true;
  MapEnv e = firstRunEnv();
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  mapSchedRequestRefresh(s);
  run(s, p, e, 60000);
  e.homeLat = p.homeLat = 12.0;
  e.homeLon = p.homeLon = 34.0;
  mapSchedRequestRefresh(s);
  run(s, p, e, 120000);
  CHECK_EQ(touches(p), 0);
  e.setupDone = true;                  // [firstrun] done
  const uint32_t doneAt = p.now;
  run(s, p, e, doneAt + 10);           // one pass
  CHECK_EQ(p.opens, 1);                // the deferred boot open, now
  CHECK_EQ(p.spawns, 1);
  CHECK(!firstJob(p).cacheOnly);
  CHECK(firstJob(p).lat == 12.0 && firstJob(p).lon == 34.0);
  CHECK_EQ(firstJob(p).rangeKm, 100);
  run(s, p, e, doneAt + 2 * 3600000u, 50);
  CHECK(!anyJobAt(p, 0.0, 0.0));
  CHECK_EQ(p.opens, 1);                // once per boot
  CHECK_EQ((int)p.files.size(), 4);    // the prefetch still fills the cache
  for (const Write& w : p.writes) CHECK_EQ(w.fileKm, w.pixelsKm);
  CHECK_EQ(p.wipes, 1);                // the erased key, re-keyed after done
  CHECK_EQ(p.frontKm, 100);
  CHECK(s.haveImage);
}

// A boot that resumes the first run part-way: Wi-Fi stored and up, so setup()
// asks for a map at once, but no location. Flash still holds RC5's maps of
// 0,0 under a 0,0 key. Nothing is loaded (the 0,0 map is never drawn),
// fetched, written or wiped until done; then the key moves to the saved
// home, wiping the 0,0 files, and the saved home is fetched.
TEST(map_resumed_first_run_waits_for_done) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  p.keyLat = p.keyLon = 0.0;           // RC5 keyed its cache at 0,0
  p.homeLat = p.homeLon = 0.0;
  p.files = {50, 100, 150, 250};
  MapEnv e = firstRunEnv();
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  mapSchedRequestRefresh(s);           // setup(): g_wifiUp at boot
  run(s, p, e, 5 * 60000);
  CHECK_EQ(touches(p), 0);
  CHECK(!s.haveImage);
  CHECK_EQ(p.frontKm, 0);
  e.homeLat = p.homeLat = 12.0;
  e.homeLon = p.homeLon = 34.0;
  mapSchedRequestRefresh(s);
  e.setupDone = true;
  run(s, p, e, p.now + 10);
  CHECK_EQ(p.opens, 1);
  CHECK_EQ(p.wipes, 1);
  CHECK_EQ(p.loads, 0);                // nothing of 0,0 reached the screen
  CHECK_EQ(p.spawns, 1);
  CHECK(firstJob(p).lat == 12.0 && firstJob(p).lon == 34.0);
  run(s, p, e, p.now + 3600000u, 50);
  CHECK(!anyJobAt(p, 0.0, 0.0));
  CHECK_EQ(p.wipes, 1);
}

// Done soon after boot with nothing asked for (the heal timer, 15 s from
// boot, has not run yet): the miss still fetches at once.
TEST(map_deferred_open_miss_fetches_without_a_request) {
  MapSched s;
  FakePort p;
  eraseFlash(p);
  p.homeLat = 12.0;
  p.homeLon = 34.0;
  MapEnv e = env(100);
  e.setupDone = false;
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  run(s, p, e, 2000);
  CHECK_EQ(touches(p), 0);
  e.setupDone = true;
  run(s, p, e, 2010);
  CHECK_EQ(p.opens, 1);
  CHECK_EQ(p.spawns, 1);
  CHECK(!firstJob(p).cacheOnly);
}

// A verified file for the saved home is shown from flash after done, with no
// display fetch, exactly as mapBegin()'s boot load would have shown it.
TEST(map_deferred_open_hit_shows_from_flash) {
  MapSched s;
  FakePort p;
  p.files = {100};                     // keyed at 12,34 (the fake's default)
  MapEnv e = env(100);
  e.setupDone = false;
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  run(s, p, e, 30000);
  CHECK_EQ(touches(p), 0);
  const uint32_t gen = s.generation;
  e.setupDone = true;
  run(s, p, e, 30010);
  CHECK_EQ(p.opens, 1);
  CHECK_EQ(p.wipes, 0);
  CHECK(s.haveImage);
  CHECK_EQ(p.frontKm, 100);
  CHECK(s.generation == gen + 1);
  CHECK_EQ(displayFetches(p, 100), 0);
}

// Security review LOW-1: the usual case has a refresh pending at done
// (setup() asked for one with Wi-Fi up, or the location save did). A hit
// must settle it, as a boot hit does: v1 of the gate then reloaded the same
// 750 KB in the same pass and repainted the map a second time right after
// "Setup complete".
TEST(map_deferred_open_hit_settles_a_pending_refresh) {
  MapSched s;
  FakePort p;
  p.files = {100};                     // keyed at 12,34 (the fake's default)
  MapEnv e = env(100);
  e.setupDone = false;
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  mapSchedRequestRefresh(s);           // setup(): g_wifiUp at boot
  run(s, p, e, 30000);
  CHECK_EQ(touches(p), 0);
  const uint32_t gen = s.generation;
  e.setupDone = true;
  run(s, p, e, 30010);                 // the pass after done
  CHECK_EQ(p.opens, 1);
  CHECK_EQ(p.loadCalls, 1);            // one read of the file, not two
  CHECK(s.generation == gen + 1);      // one repaint, not two
  CHECK(!s.refreshWanted);
  CHECK(!s.retryArmed);
  run(s, p, e, 60000);
  CHECK_EQ(p.loadCalls, 1);
  CHECK(s.generation == gen + 1);
  CHECK_EQ(displayFetches(p, 100), 0);
}

// No usable filesystem: there is nothing to open, and the map is fetched
// after done like any boot without a cache.
TEST(map_deferred_without_fs_fetches_only) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  e.fsOk = false;
  e.setupDone = false;
  mapSchedInit(s);
  mapSchedBootDeferred(s);
  run(s, p, e, 30000);
  CHECK_EQ(touches(p), 0);
  e.setupDone = true;
  run(s, p, e, 30010);
  CHECK_EQ(p.opens, 0);
  CHECK_EQ(p.spawns, 1);
}

// A configured boot is untouched: mapBegin() opened the cache itself, and
// the scheduler never opens it a second time.
TEST(map_configured_boot_never_reopens) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 3600000u, 50);
  CHECK_EQ(p.opens, 0);
  CHECK_EQ((int)p.files.size(), 4);
}

// ---- Rule 45: the two-task cap (logic/net_cap) ----
// A deferral is not a failure: the map neither backs off nor arms a retry,
// keeps its want, reads nothing more from flash while it waits, and spawns
// on the first pass the cap allows.

TEST(map_cap_defers_the_display_fetch_without_failing_it) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  p.capOpen = false;
  const MapEnv e = env(100);
  mapSchedInit(s);
  mapSchedRequestRefresh(s);
  run(s, p, e, 30000);
  CHECK_EQ(p.spawns, 0);
  CHECK(p.capAsks > 1000);                  // it kept asking, every pass
  CHECK_EQ((int)s.autoBackoff.fails, 0);
  CHECK(!s.retryArmed);
  CHECK(s.refreshWanted);
  CHECK(p.loadCalls <= 1);                  // the miss is known: no flash per pass
  p.capOpen = true;
  run(s, p, e, p.now + 20);
  CHECK_EQ(p.spawns, 1);
  CHECK(!p.jobs.back().cacheOnly);
  CHECK_EQ(p.jobs.back().rangeKm, 100);
}

TEST(map_cap_defers_a_prefetch_without_backoff_or_flash) {
  MapSched s;
  FakePort p;
  p.cdnUp = true;
  p.capOpen = false;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  run(s, p, e, 60000);
  CHECK_EQ(p.spawns, 0);
  CHECK(p.capAsks > 1000);
  CHECK_EQ(p.cacheHasCalls, 0);             // no FFat.open per pass while deferred
  CHECK_EQ((int)s.autoBackoff.fails, 0);
  p.capOpen = true;
  run(s, p, e, p.now + 20);
  CHECK_EQ(p.spawns, 1);
  CHECK(p.jobs.back().cacheOnly);
}

// Asked only when a spawn is genuinely next: with every range known to be
// cached, an idle scheduler never asks, so airradar_net_spawn_deferred_total
// counts real deferred spawns and the map holds no phantom place in the queue.
TEST(map_cap_not_asked_with_nothing_to_fetch) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  static const int steps[] = AR_RANGE_STEPS;
  for (int km : steps) p.files.insert(km);
  run(s, p, e, 5000);                       // the prefetch learns they are all there
  const int asks = p.capAsks;
  run(s, p, e, p.now + 10u * 60u * 1000u);
  CHECK_EQ(p.capAsks, asks);
  CHECK_EQ(p.spawns, 0);
}

// The cap is asked before the TLS gate (the cheaper question first), and a
// shut gate still behaves as before once the cap allows.
TEST(map_cap_asked_before_the_tls_gate) {
  MapSched s;
  FakePort p;
  p.gateOpen = false;
  p.capOpen = false;
  const MapEnv e = env(100);
  mapSchedInit(s);
  mapSchedRequestRefresh(s);
  run(s, p, e, 1000);
  CHECK(!s.retryArmed);                     // deferred: the gate was never asked
  p.capOpen = true;
  run(s, p, e, p.now + 20);
  CHECK(s.retryArmed);                      // gate shut: the old quiet retry
  CHECK_EQ(p.spawns, 0);
}
