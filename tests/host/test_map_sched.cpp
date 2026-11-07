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
  std::set<int> legacyFiles;       // R2-C1: v7.2.x files, no trailer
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
  bool cacheHas(int km) override { cacheHasCalls++; return files.count(km) != 0; }
  MapLoad cacheLoadFront(int km) override {
    const bool legacy = legacyFiles.count(km) != 0;
    if (!files.count(km) && !legacy) return MAPL_MISS;
    if (writing && wrSrc == MAP_BUF_FRONT) frontTouchedWhileWriting = true;
    loads++;
    frontKm = km;
    return legacy ? MAPL_LEGACY : MAPL_OK;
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
    legacyFiles.clear();
    wipes++;
    keyLat = homeLat;
    keyLon = homeLon;
  }
  bool cacheQueueWrite(int km, MapBuf src) override {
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
    legacyFiles.erase(wrKm);       // overwritten in place, now with a trailer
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
  mapSchedBootLoaded(s, e.rangeKm, e.homeLat, e.homeLon, false);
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

// ---- R2-C1: a kept v7.2.x map is shown, then replaced in place ----

static int displayFetches(const FakePort& p, int km) {
  int n = 0;
  for (const MapJob& j : p.jobs) n += (!j.cacheOnly && j.rangeKm == km);
  return n;
}

// The upgrade the owner chose: all four v7.2.6 files kept. The shown one gets
// a verified fetch of its own (a prefetch skips the shown range, so nothing
// else would ever replace it), and the other three are prefetched because a
// legacy file never counts as cached.
TEST(map_legacy_boot_shown_then_replaced_in_place) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  mapSchedInit(s);
  p.legacyFiles = {50, 100, 150, 250};
  p.frontKm = 100;
  mapSchedBootLoaded(s, 100, e.homeLat, e.homeLon, true);
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);
  CHECK_EQ(displayFetches(p, 100), 1);
  CHECK(p.legacyFiles.empty());
  CHECK_EQ((int)p.files.size(), 4);
  for (const Write& w : p.writes) CHECK_EQ(w.fileKm, w.pixelsKm);
  CHECK_EQ(p.frontKm, 100);
  CHECK(s.haveImage);
  CHECK_EQ(p.loads, 0);          // the shown file is never re-read from flash
}

// ... and while the provider still serves nothing usable, the kept map stays
// on screen, untouched: no flash re-read per retry (each would be a 768 KB
// read and a full map repaint, rule 8), no write, and retries on the backoff.
TEST(map_legacy_survives_provider_outage) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  mapSchedInit(s);
  p.legacyFiles = {100};
  p.frontKm = 100;
  mapSchedBootLoaded(s, 100, e.homeLat, e.homeLon, true);
  run(s, p, e, 10 * 60000);
  std::printf("    R2-C1 outage: %d spawns, %d display, %d loads in 10 min\n", p.spawns,
              displayFetches(p, 100), p.loads);
  CHECK(displayFetches(p, 100) >= 1);
  CHECK(p.spawns <= 6);
  CHECK_EQ(p.loads, 0);
  CHECK_EQ(s.generation, 1u);
  CHECK(p.writes.empty());
  CHECK_EQ(p.frontKm, 100);
  CHECK(s.haveImage);
}

// A range change onto a kept file shows it at once, with no network -- and it
// is then verified like the boot one.
TEST(map_legacy_range_change_shown_offline_then_verified) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);
  p.legacyFiles = {50};
  e.rangeKm = 50;
  e.wifiUp = false;
  mapSchedRequestRefresh(s);
  run(s, p, e, 2000);
  CHECK_EQ(p.frontKm, 50);
  CHECK_EQ(s.appliedRange, 50);
  CHECK_EQ(p.spawns, 0);
  e.wifiUp = true;
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);
  CHECK_EQ(displayFetches(p, 50), 1);
  CHECK(p.legacyFiles.empty());
  CHECK(p.files.count(50) == 1);
}

// R3-C3: a kept map is on screen (provider down, so it stays) and the home
// moves by less than showingKept's tolerance. The reload is rightly skipped,
// but the key check went with it: /mp/key kept naming the old home, the old
// files stayed "legacy-allowed", and the next boot wiped everything,
// including the verified file fetched for the new home.
TEST(map_small_home_move_on_kept_map_still_rekeys) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  mapSchedInit(s);
  p.legacyFiles = {50, 100, 150, 250};
  p.frontKm = 100;
  mapSchedBootLoaded(s, 100, e.homeLat, e.homeLon, true);
  run(s, p, e, 60000);                       // provider down: kept map stays
  CHECK_EQ(p.wipes, 0);
  e.homeLat += 0.005;                        // ~550 m, inside kHomeEps
  p.homeLat = e.homeLat;
  mapSchedRequestRefresh(s);
  run(s, p, e, 70000);
  CHECK(p.validateCalls >= 1);
  CHECK_EQ(p.wipes, 1);
  CHECK(p.keyLat == e.homeLat);              // the key names the new home
  CHECK(p.legacyFiles.empty());              // old-home files are not kept as legacy
  CHECK_EQ(p.frontKm, 100);                  // still on screen until replaced
  CHECK(s.haveImage);
  p.cdnUp = true;
  run(s, p, e, 10 * 60000);
  CHECK(displayFetches(p, 100) >= 1);
  CHECK(p.files.count(100) == 1);            // verified for the new home
  CHECK_EQ(p.wipes, 1);                      // and never wiped again
}

// v7.3.0: the provider switch makes every CARTO-recipe file "kept" (cache_rec
// classifies an older-recipe trailer as MAPL_LEGACY). On a device that cached
// CARTO's placeholder, that file must survive any number of failed Esri
// fetches -- a refused tile, a refused mosaic and an unreachable host all end
// the task as failed -- and be overwritten in place, never wiped, once one
// verifies. Nothing touches flash until then.
TEST(map_old_recipe_file_never_wiped_by_failures_then_replaced) {
  MapSched s;
  FakePort p;
  const MapEnv e = env(100);
  mapSchedInit(s);
  p.legacyFiles = {50, 100, 150, 250};
  p.frontKm = 100;
  mapSchedBootLoaded(s, 100, e.homeLat, e.homeLon, true);
  run(s, p, e, 30 * 60000, 50);                  // half an hour of failures
  CHECK(p.spawns >= 1);
  CHECK(p.writes.empty());
  CHECK_EQ(p.wipes, 0);
  CHECK_EQ((int)p.legacyFiles.size(), 4);
  CHECK(p.files.empty());
  CHECK_EQ(p.frontKm, 100);
  CHECK(s.haveImage);
  p.cdnUp = true;                                // the provider answers
  run(s, p, e, p.now + 2 * 3600000u, 50);        // within the 1 h backoff cap
  CHECK(p.legacyFiles.empty());
  CHECK_EQ((int)p.files.size(), 4);
  for (const Write& w : p.writes) CHECK_EQ(w.fileKm, w.pixelsKm);
  CHECK_EQ(p.wipes, 0);
  CHECK_EQ(p.frontKm, 100);
}

// C-L1: the panel credits whoever made the pixels on screen. A kept file is
// from an older recipe -- every one of those is CARTO's -- so until the first
// verified fetch replaces it, crediting the configured provider would put
// Esri's name on CARTO's map. No image, no credit.
TEST(map_credit_follows_the_front_image) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  mapSchedInit(s);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_NONE);
  p.legacyFiles = {50, 100};
  p.frontKm = 100;
  mapSchedBootLoaded(s, 100, e.homeLat, e.homeLon, true);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_LEGACY);
  run(s, p, e, 60000);                       // provider down: still the kept map
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_LEGACY);
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);                   // the verified fetch replaces it
  CHECK_EQ(p.frontKm, 100);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_PROVIDER);
}

TEST(map_credit_on_range_change_and_verified_boot) {
  MapSched s;
  FakePort p;
  MapEnv e = env(100);
  bootWithCurrentCached(s, p, e);            // a recipe-5 file at boot
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_PROVIDER);
  p.legacyFiles = {50};                      // a range change onto a kept file,
  e.rangeKm = 50;                            // offline
  e.wifiUp = false;
  mapSchedRequestRefresh(s);
  run(s, p, e, 2000);
  CHECK_EQ(p.frontKm, 50);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_LEGACY);
  e.wifiUp = true;
  p.cdnUp = true;
  run(s, p, e, 5 * 60000);
  CHECK_EQ((int)mapSchedCredit(s), (int)MAPCR_PROVIDER);
}

