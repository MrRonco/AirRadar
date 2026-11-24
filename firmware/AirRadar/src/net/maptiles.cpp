// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// maptiles.cpp — the slippy-tile base map for the scope. The provider (host,
// URL template, PNG or JPEG, tone remap) is config.h's provider block.
//
// Flow: mapRequestRefresh() (loop ctx) arms a fetch. mapLoop() (loop ctx)
// snapshots {lat,lon,rangeKm} into a job struct and spawns a core-0 task.
// The task downloads the 5x3 tile grid around home, decodes the tiles into
// a 1280x768 mosaic, nearest-neighbour resamples the metre-window into the
// BACK buffer at MAP_SIZE with the provider's tone remap, then the approved
// blue tint + coverage lens + bezel, then sets stitchedReady. mapLoop() swaps front/back and bumps the generation counter
// so the UI re-sets its image source. A failed fetch never touches the front
// buffer; it earns one 30 s retry, then waits for the next refresh request.
//
// Threading contract: the task touches ONLY module-private buffers and
// volatile flags — no g_set reads (job snapshot is taken in loop context),
// no g_tracks, no lv_* calls (the lv_img_dsc_t is plain data).

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_heap_caps.h>
#include <FFat.h>
#include <math.h>
#include <string.h>
#include "maptiles.h"
#include "net_busy.h"
#include "net_tasks.h"
// Pixel arithmetic only -- no LVGL, no globals -- so it is safe on core 0.
#include "../ui/bezel.h"
#include "fscache.h"
#include "../logic/tile_decode.h"
#include "../logic/tile_provider.h"
#include "../logic/map_sched.h"
#include "../logic/cache_rec.h"
#include "../logic/crc32.h"
#include "../logic/tile_guard.h"
#include "tile_slot.h"
#include "../logic/fetch_budget.h"
#include "deadline_client.h"

// ---------- file-local constants ----------
static const int      TILE_PX          = 256;                  // slippy tile edge
static_assert(TILE_PX % kTileMcuPx == 0, "tileDecodeJpeg refuses a tile edge of partial MCUs");
// 5x3, not 3x3: the output is now 800x480 at the disc's metres-per-pixel, so a
// 768 px mosaic no longer spans it. Worst-case centring needs 2 tiles of margin
// horizontally and 1 vertically.
static const int      GRID_W           = 5;
static const int      GRID_H           = 3;
static const int      MOSAIC_W         = TILE_PX * GRID_W;     // 1280
static const int      MOSAIC_H         = TILE_PX * GRID_H;     // 768
static const int      ZOOM_MIN         = 3;
static const int      ZOOM_MAX         = 12;
static const size_t   TILE_BUF_BYTES   = 80 * 1024;            // one tile body (Esri: 2-11 KB)
static const size_t   MAP_BUF_BYTES    = (size_t)MAP_W * MAP_H * 2;   // 768,000
static const size_t   MOSAIC_BUF_BYTES = (size_t)MOSAIC_W * MOSAIC_H * 2;
static const uint32_t HTTP_TIMEOUT_MS  = 10000;
static const uint32_t STALL_TIMEOUT_MS = 4000;                 // mid-stream stall guard
static const double   MERC_MPP_Z0      = 156543.03;            // m/px at z0, equator

// Blue tint ramp (matches the approved mock) + edge vignette.
// HARDWARE-TUNED: x2.6 lift (calibrated on a dark z8 tile) rendered water
// neon-bright at the z9-z11 the scope actually uses. x1.6 + lower blue floor
// matched the approved slate-dark mock on the real panel.
//
// F1: dropped to x1.1. The map is the FIELD the instrument is drawn on, and
// at x1.6 its brightest water was competing with the aircraft glyphs sitting
// on top of it -- the review's phrase was that the ground reads as a
// photograph rather than as a chart. This value was calibrated on the panel
// and has NOT been re-checked there since the change; it is one constant, and
// 16 is what to put back if the ground now looks dead rather than quiet.
static const int   TINT_LUM_NUM      = 11;   // luminance boost x1.1 (was 16)
static const int   TINT_LUM_DEN      = 10;
static const int   TINT_R_PCT        = 32,  TINT_R_ADD = 7;
static const int   TINT_G_PCT        = 62,  TINT_G_ADD = 14;
static const int   TINT_B_PCT        = 105, TINT_B_ADD = 26;
static const float VIGNETTE_STRENGTH = 0.55f;
// The provider's own tone remap, before all of the above (config.h).
static const TileTone kTileTone = {AR_TILE_TONE_BASE, AR_TILE_TONE_PIVOT, AR_TILE_TONE_NUM,
                                   AR_TILE_TONE_DEN};
static const bool     kTileJpeg = AR_TILE_FORMAT == AR_TILE_FMT_JPEG;

// ---------- persistent tile cache ----------
// The stitched map only depends on {lat, lon, rangeKm}. Coordinates change
// almost never, so re-fetching 15 tiles on every boot and every range change
// was pure waste — and it ran on TLS, the one subsystem that stops working
// when internal heap degrades. Cached blobs make the map survive reboots and
// work with the TLS gate shut.
//   /mp/key    "lat,lon,r<recipe>": WHERE the cache was built. Only the place
//              decides a wipe (R2-C1); the recipe suffix is informational.
//   /mp/r<km>  raw RGB565 (MAP_BUF_BYTES) + a trailer naming the recipe, range
//              and place it depicts (logic/cache_rec, rule 24). /mp/key alone
//              could not tell /mp/r50 from /mp/r150, so a wrong-scale blob
//              written by the C2 bug was trusted forever. The trailer is the
//              authority on WHAT a file holds.
static const char   kCacheDir[]   = "/mp";
static const size_t kCacheChunk   = 32 * 1024;   // per loop pass — see below
static const size_t kCacheFileBytes = MAP_BUF_BYTES + kMapTrailerBytes;
static bool     s_fsOk        = false;
static const uint16_t* s_wrSrc = nullptr;        // pending chunked write
static size_t   s_wrOff       = 0;
static int      s_wrRange     = 0;
static uint8_t  s_wrTrailer[kMapTrailerBytes];   // written after the last chunk
static File     s_wrFile;
static bool     s_wrOpen      = false;          // R3-C6: opened on a quiet bus
static double   s_keyLat = 999, s_keyLon = 999;  // coords the cache was built for

// ---------- module state ----------
// Buffers: front is read by LVGL (loop ctx); back is written by the fetch
// task; mosaic + tileBuf are task-private scratch. All PSRAM.
static uint16_t* s_bufA    = nullptr;
static uint16_t* s_bufB    = nullptr;
static uint16_t* s_front   = nullptr;
static uint16_t* s_back    = nullptr;
static uint16_t* s_mosaic  = nullptr;
static uint8_t*  s_tileBuf = nullptr;
static void*     s_jpegPool = nullptr;             // TJpgDec work memory, per fetch

static lv_img_dsc_t s_imgDsc;                  // describes s_front for the UI

// The task's job (MapJob, logic/map_sched.h). Written in loop context by the
// port's spawnFetch() immediately before the task is created.
static MapJob s_job;

static volatile bool s_fetchInFlight = false;  // task alive
bool mapFetchBusy() { return s_fetchInFlight; }
static volatile bool s_stitchedReady = false;  // back buffer complete (set LAST)
static volatile bool s_fetchFailed   = false;  // task reported failure
// Why the last fetch ended, for mapStatusReason(). Written by the task before
// it sets its flags; one byte, so the loop-side read cannot tear.
static volatile uint8_t s_reason     = MAPR_NONE;

// Every scheduling decision -- what the front buffer shows, when to fetch,
// retry, prefetch or back off -- lives in logic/map_sched, where it is host
// tested. This file supplies the side effects through MapPort (below).
static MapSched s_sched;

static void cachePath(int km, char* out, size_t cap) {
  snprintf(out, cap, "%s/r%d", kCacheDir, km);
}

// The trailer must cover everything the CACHED PIXELS depend on, not just
// where they are (rule 24): changing the tile style or the tint ramp with a
// place-only check leaves a device showing the old map forever -- the fetch
// never runs, so there is nothing to notice. AR_MAP_RECIPE (config.h) names
// the recipe. rc1 also wiped every v7.2.x file at boot for the trailer;
// R2-C1 stopped that, and since v7.3.0 such a file is simply never drawn
// (logic/cache_rec) until the next fetch of its range overwrites it.

static void cacheKeyNow(char* out, size_t cap) {
  mapKeyFormat(out, cap, g_set.homeLat, g_set.homeLon, AR_MAP_RECIPE);
}

// Drop every cached range. Four FAT updates (rule 22), so only for a reason
// that makes every file wrong: a new home, or no key saying where they are.
static void cacheWipe(const char* why) {
  if (!s_fsOk) return;
  static const int steps[] = AR_RANGE_STEPS;
  char path[24];
  for (int km : steps) { cachePath(km, path, sizeof(path)); FFat.remove(path); }
  fsFlashNote(millis());
  Serial.printf("[map] cache wiped (%s)\n", why);
}

static void cacheWriteKey() {
  char keyNow[40]; cacheKeyNow(keyNow, sizeof(keyNow));
  File nf = FFat.open("/mp/key", FILE_WRITE);
  if (nf) { nf.print(keyNow); nf.close(); }
  fsFlashNote(millis());
}

// Home moved? Every blob is now wrong. Wipe and re-key.
static void cacheValidateKey() {
  if (!s_fsOk) return;
  if (fabs(s_keyLat - g_set.homeLat) < 1e-6 &&
      fabs(s_keyLon - g_set.homeLon) < 1e-6) return;
  cacheWipe("location changed");
  s_keyLat = g_set.homeLat; s_keyLon = g_set.homeLon;
  cacheWriteKey();
}

// What a blob for `km` at the current home is (logic/cache_rec). The latitude
// is clamped exactly as the fetch job clamps it (mapClampLat), or a polar home
// could never match its own cache.
static MapCacheUse cacheClassify(File& f, int km) {
  uint8_t t[kMapTrailerBytes];
  const size_t size = f.size();
  const bool haveTrailer = size == kCacheFileBytes && f.seek(MAP_BUF_BYTES) &&
                           f.read(t, sizeof(t)) == (int)sizeof(t);
  return mapCacheClassify(size, MAP_BUF_BYTES, haveTrailer ? t : nullptr, AR_MAP_RECIPE,
                          km, mapClampLat(g_set.homeLat), g_set.homeLon);
}

// "Cached" for the prefetch means VERIFIED: an older recipe's file is not, so
// the prefetch fetches that range and overwrites it in place.
static bool cacheHas(int km) {
  if (!s_fsOk) return false;
  char path[24];
  cachePath(km, path, sizeof(path));
  File f = FFat.open(path, FILE_READ);
  if (!f) return false;
  bool ok = cacheClassify(f, km) == MAPC_USE;
  f.close();
  return ok;
}

// Load a cached range straight into the FRONT buffer. Loop context; ~750 KB of
// cached flash reads, which go through the cache and do not stall the panel.
// The trailer is checked BEFORE any pixel is read, so a foreign blob never
// reaches the buffer the UI is showing.
static MapLoad cacheLoad(int km, uint16_t* dst) {
  if (!s_fsOk) return MAPL_MISS;
  char path[24];
  cachePath(km, path, sizeof(path));
  File f = FFat.open(path, FILE_READ);
  if (!f) return MAPL_MISS;
  const MapCacheUse use = cacheClassify(f, km);
  if (use == MAPC_REJECT) {
    // Not removed: a delete is a flash write (rule 22), and the next fetch of
    // this range overwrites the file anyway. This is also the upgrade path:
    // a v7.2.x or older-recipe file is closed unread, so a boot that finds
    // one writes nothing (R2-C1) and draws nothing.
    f.close();
    Serial.printf("[map] cache r%d stale or foreign - ignored\n", km);
    return MAPL_MISS;
  }
  bool ok = f.seek(0) &&
            (f.read((uint8_t*)dst, MAP_BUF_BYTES) == (int)MAP_BUF_BYTES);
  f.close();
  if (!ok) {
    FFat.remove(path);
    fsFlashNote(millis());
    Serial.printf("[map] cache r%d corrupt\n", km);
    return MAPL_MISS;
  }
  Serial.printf("[map] cache hit r%d (no network)\n", km);
  return MAPL_OK;
}

// The boot open: settle /mp/key, then load `km` into FRONT. mapBegin() runs
// it on a configured boot; during the first run the scheduler runs it on its
// first pass after setup is done (MapPort::cacheOpen), so an erased panel's
// "no usable key" wipe and key write come after "[firstrun] done", not under
// the keyboards.
static MapLoad cacheOpen(int km) {
  if (!s_fsOk) return MAPL_MISS;
  if (!FFat.exists(kCacheDir)) FFat.mkdir(kCacheDir);
  char keyOld[40] = "";
  File kf = FFat.open("/mp/key", FILE_READ);
  if (kf) { size_t n = kf.read((uint8_t*)keyOld, sizeof(keyOld) - 1);
            keyOld[n] = 0; kf.close(); }
  // R2-C1: an upgrade at the same home touches nothing on flash. Only a
  // missing key or another place wipes; a recipe change is settled file by
  // file by the trailer, as each range is refetched.
  if (mapKeyBootPlan(keyOld, g_set.homeLat, g_set.homeLon) == MAPKEY_REKEY) {
    MapKey k;
    cacheWipe(mapKeyParse(keyOld, &k) ? "location changed" : "no usable key");
    cacheWriteKey();
  }
  // A cache hit means the map is on screen before Wi-Fi even associates.
  s_keyLat = g_set.homeLat; s_keyLon = g_set.homeLon;
  return cacheLoad(km, s_front);
}

// Queue a chunked write. Flash WRITES disable the cache and stall the LCD DMA
// (flash and PSRAM share the MSPI bus), so a single 750 KB blocking write would
// visibly tear the panel for over a second. Dribbling it out kCacheChunk at a
// time across loop passes keeps each stall imperceptible.
// lat/lon: the place the pixels depict (the job's, already clamped).
// Nothing touches flash here: the open waits in cachePumpWrite for a quiet
// bus (R3-C6), so it is the pump that owns every map write.
static bool cacheQueueWrite(int km, const uint16_t* src, double lat, double lon) {
  if (!s_fsOk || s_wrSrc) return false;
  s_wrSrc = src; s_wrOff = 0; s_wrRange = km; s_wrOpen = false;
  mapTrailerEncode(s_wrTrailer, AR_MAP_RECIPE, km, lat, lon);
  return true;
}

// The open is the write's first flash operation (FATFS creates or truncates
// the file), so it is what waits for AR_FS_WRITE_GUARD_MS after any earlier
// flash operation -- since v7.3.0 only the map's own wipe, re-key or remove;
// the chunks after it never wait (logic/flash_gate). An open
// that fails ends the write as a failure, which stops prefetching for this
// boot like any other failed write (C1).
static MapWrite cacheOpenWhenQuiet() {
  const uint32_t now = millis();
  if (fsFlashWriteStep(s_wrOpen, now) == FLASHW_WAIT) return MAPW_BUSY;
  char path[24];
  cachePath(s_wrRange, path, sizeof(path));
  s_wrFile = FFat.open(path, FILE_WRITE);
  fsFlashNote(now);
  if (!s_wrFile) {
    Serial.printf("[map] cache open failed r%d\n", s_wrRange);
    s_wrSrc = nullptr; s_wrOff = 0;
    return MAPW_DONE_FAIL;
  }
  s_wrOpen = true;
  return MAPW_BUSY;
}

static MapWrite cachePumpWrite() {
  if (!s_wrSrc) return MAPW_IDLE;
  if (!s_wrOpen) return cacheOpenWhenQuiet();
  size_t n = MAP_BUF_BYTES - s_wrOff;
  if (n > kCacheChunk) n = kCacheChunk;
  size_t w = s_wrFile.write((const uint8_t*)s_wrSrc + s_wrOff, n);
  fsFlashNote(millis());
  s_wrOff += w;
  if (w != n || s_wrOff >= MAP_BUF_BYTES) {
    // The trailer rides in the same pass as the last chunk: same open file,
    // same close, so it adds bytes, not a flash operation (rule 22).
    bool ok = (s_wrOff >= MAP_BUF_BYTES) &&
              s_wrFile.write(s_wrTrailer, sizeof(s_wrTrailer)) == sizeof(s_wrTrailer);
    s_wrFile.close();
    if (!ok) { char p2[24]; cachePath(s_wrRange, p2, sizeof(p2)); FFat.remove(p2); }
    Serial.printf("[map] cache r%d %s\n", s_wrRange, ok ? "written" : "write failed");
    s_wrSrc = nullptr; s_wrOff = 0; s_wrOpen = false;
    return ok ? MAPW_DONE_OK : MAPW_DONE_FAIL;
  }
  return MAPW_BUSY;
}

// ============================================================
//  Task-side helpers (core 0) — module buffers only
// ============================================================

// Pick the integer zoom whose metres/pixel best matches the scope scale.
static int chooseZoom(double latDeg, int rangeKm) {
  const double target = (2.0 * (double)rangeKm * 1000.0) / (double)MAP_SIZE;
  const double cosLat = cos(latDeg * M_PI / 180.0);
  int best = ZOOM_MIN;
  double bestErr = 1e30;
  for (int z = ZOOM_MIN; z <= ZOOM_MAX; z++) {
    const double mpp = MERC_MPP_Z0 * cosLat / (double)(1 << z);
    const double err = fabs(mpp - target);
    if (err < bestErr) { bestErr = err; best = z; }
  }
  return best;
}

// GET one tile body into s_tileBuf (readBytes loop honouring Content-Length,
// same pattern as the proven v6 Esri fetch). Nothing is validated here:
// net/tile_slot sniffs the body and runs png_check or jpeg_check before
// either decoder sees it.
static bool fetchTileToBuf(DeadlineClient<WiFiClientSecure>& client, int z, int x, int y,
                           size_t& outLen) {
  outLen = 0;
  char url[kTileUrlBytes];
  if (!tileUrlFormat(url, sizeof(url), AR_TILE_HOST, AR_TILE_PATH, z, x, y)) {
    Serial.printf("[map] tile %d/%d/%d: AR_TILE_PATH does not form a URL\n", z, x, y);
    return false;
  }
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setUserAgent(AR_USER_AGENT);
  if (!http.begin(client, url)) {
    Serial.printf("[map] http.begin failed: %s\n", url);
    return false;
  }
  // Review round 1 (security M3): the request and its headers inside one
  // deadline. Armed at the GET, not at connect(), because the connection is
  // usually reused between tiles and then connect() is never called; so the
  // budget also covers a fresh connection's TCP connect and handshake.
  client.armDeadline(AR_MAP_TILE_HEAD_MS, AR_FETCH_HEAD_MAX_BYTES);
  const int code = http.GET();
  if (client.deadlinePassed()) Serial.println("[map] tile headers cut off at the deadline");
  client.disarmDeadline();              // the body has its own budget below
  if (code != 200) {
    Serial.printf("[map] tile %d/%d/%d -> HTTP %d\n", z, x, y, code);
    http.end();
    return false;
  }
  const int clen = http.getSize();
  if (clen > (int)TILE_BUF_BYTES) {
    Serial.printf("[map] tile %d/%d/%d too big (%d B)\n", z, x, y, clen);
    http.end();
    return false;
  }
  WiFiClient* st = http.getStreamPtr();
  size_t total = 0;
  // C8: the stall guard as before, plus an overall deadline per tile, so one
  // drip-fed tile cannot hold the TLS slot (and the whole mosaic) for minutes.
  FetchBudget b;
  budgetStart(b, millis(), AR_TILE_BODY_MS, STALL_TIMEOUT_MS, TILE_BUF_BYTES);
  while (http.connected() && (clen < 0 || (int)total < clen) &&
         budgetCheck(b, millis()) == BUDGET_OK) {
    const size_t avail = st->available();
    if (avail) {
      size_t chunk = TILE_BUF_BYTES - total;
      if (avail < chunk) chunk = avail;
      const int r = st->readBytes(s_tileBuf + total, chunk);
      if (r > 0) { total += (size_t)r; budgetGot(b, millis(), (size_t)r); }
    } else {
      delay(4);
    }
  }
  http.end();
  if (clen >= 0 && total < (size_t)clen) {
    Serial.printf("[map] tile %d/%d/%d short read (%u/%d B)\n",
                  z, x, y, (unsigned)total, clen);
    return false;
  }
  outLen = total;
  return true;                          // validated by decodeTileToMosaic's path
}

// Decode s_tileBuf into the mosaic at grid slot (gx,gy): net/tile_slot,
// by what the body is (JPEG or PNG). Timed into totalMs / worstMs.
static bool decodeTileToMosaic(LGFX_Sprite& spr, size_t len, int gx, int gy,
                               TileStats& stats, uint32_t& totalMs, uint32_t& worstMs) {
  TileSlotJob j;
  j.body = s_tileBuf;
  j.len = len;
  j.maxLen = TILE_BUF_BYTES;
  j.slot = &s_mosaic[(size_t)gy * TILE_PX * MOSAIC_W + (size_t)gx * TILE_PX];
  j.stride = MOSAIC_W;
  j.edge = TILE_PX;
  j.pool = s_jpegPool;
  j.poolLen = kTileJpegPoolBytes;
  j.gx = gx;
  j.gy = gy;
  const uint32_t t0 = millis();
  const bool ok = tileSlotDecode(spr, j, stats);
  const uint32_t ms = millis() - t0;
  totalMs += ms;
  if (ms > worstMs) worstMs = ms;
  return ok;
}

// Fetch + stitch the 3x3 grid around home into s_mosaic. Outputs the home
// position in mosaic pixels (fractional tile coords). False on any tile
// failure — out-of-bounds y rows are skipped (left black), not failures.
// Between tiles, hand the TLS slot to a waiting essential caller (the feed's
// cloud pass) and take it back afterwards (C8: the slot used to be held for
// the whole mosaic). False if it could not be had back in time.
static bool yieldTlsBetweenTiles(WiFiClientSecure& client, bool& tlsHeld) {
  if (!tlsYieldRequested()) return true;
  client.stop();                        // the session is torn down with the slot
  tlsRelease();
  tlsHeld = false;
  Serial.println("[map] TLS slot handed to the feed between tiles");
  const uint32_t t0 = millis();
  while (!(tlsHeld = tlsTryAcquire())) {   // denied while the feed still waits
    if ((uint32_t)(millis() - t0) >= AR_MAP_TLS_REACQUIRE_MS) return false;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  return true;
}

static bool buildMosaic(const MapJob& job, int z, double& cxPx, double& cyPx,
                        MapReason& why, bool& tlsHeld) {
  why = MAPR_TILE_FETCH;
  const int    n      = 1 << z;
  const double latRad = job.lat * M_PI / 180.0;
  const double xtF    = (job.lon + 180.0) / 360.0 * (double)n;
  const double ytF    = (1.0 - asinh(tan(latRad)) / M_PI) / 2.0 * (double)n;
  const int    xt     = (int)floor(xtF);
  const int    yt     = (int)floor(ytF);
  cxPx = (xtF - (double)(xt - GRID_W / 2)) * TILE_PX;
  cyPx = (ytF - (double)(yt - GRID_H / 2)) * TILE_PX;

  memset(s_mosaic, 0, MOSAIC_BUF_BYTES);

  LGFX_Sprite spr(nullptr);             // the PNG path's decode target only:
  spr.setColorDepth(16);                // made here for a PNG provider, else
  spr.setPsram(true);                   // on the first PNG tile, if one comes
  if (!kTileJpeg && !spr.createSprite(TILE_PX, TILE_PX)) {
    Serial.println("[map] tile sprite alloc failed");
    why = MAPR_NO_MEMORY;
    return false;
  }
  MosaicGuard guard;                    // a provider's stand-in is no map
  mosaicGuardInit(guard, AR_TILE_NODATA_LUMA);

  DeadlineClient<WiFiClientSecure> client;
  client.setHandshakeTimeout(AR_TLS_HANDSHAKE_S);   // the core's default is 120 s
  // Keyless public tile host (server.arcgisonline.com, CloudFront). Like
  // every TLS client in this firmware it validates no certificate, so a
  // tile body is untrusted input: jpeg_check / png_check, the patched
  // decoder and tile_guard are what stand between it and the mosaic.
  client.setInsecure();
  bool ok = true;
  uint32_t decodeMs = 0, worstMs = 0;   // the HIL decode-cost item reads these
  // Code review round 1, M2: the whole mosaic has a deadline, checked before
  // each tile, so a slow CDN cannot hold the optional slot for 15 tiles'
  // worst case. A fetch failure like any other: the B2 backoff applies.
  FetchBudget mosaic;
  budgetStart(mosaic, millis(), AR_MAP_MOSAIC_MS, 0, 0);
  for (int gy = 0; gy < GRID_H && ok; gy++) {
    const int ty = yt - GRID_H / 2 + gy;
    if (ty < 0 || ty >= n) continue;    // beyond the poles: leave black
    for (int gx = 0; gx < GRID_W && ok; gx++) {
      int tx = (xt - GRID_W / 2 + gx) % n;   // wrap across the antimeridian
      if (tx < 0) tx += n;
      size_t len = 0;
      TileStats stats = {false, 0};
      if (budgetCheck(mosaic, millis()) != BUDGET_OK) {
        Serial.printf("[map] mosaic past its %lu s deadline - abandoned\n",
                      (unsigned long)(AR_MAP_MOSAIC_MS / 1000UL));
        ok = false;
      } else if (!yieldTlsBetweenTiles(client, tlsHeld)) {
        ok = false;
        why = MAPR_TLS_BUSY;
      } else if (!fetchTileToBuf(client, z, tx, ty, len)) {
        ok = false;
      } else if (!decodeTileToMosaic(spr, len, gx, gy, stats, decodeMs, worstMs)) {
        // Decoded before the guard sees it: the verdict is about pixels.
        ok = false;
        why = MAPR_DECODE;
      } else if (!mosaicGuardAdd(guard, crc32Update(0, s_tileBuf, len), stats)) {
        // Stop at the first stand-in: the rest of the mosaic is refused
        // anyway, and each further tile is a TLS round trip.
        ok = false;
      }
    }
  }
  if (spr.getBuffer()) spr.deleteSprite();
  // Decode is on core 0 with no deadline of its own (AR_TILE_BODY_MS covers
  // the download): security review S-S6. Stack: the 12 KB task's high water.
  Serial.printf("[map] decode %lu ms in all, worst tile %lu ms, stack free %u B\n",
                (unsigned long)decodeMs, (unsigned long)worstMs,
                (unsigned)uxTaskGetStackHighWaterMark(NULL));
  const TileGuard verdict = mosaicGuardVerdict(guard);
  if (verdict == TILEG_PLACEHOLDER || verdict == TILEG_IDENTICAL) {
    // Never stitched, never cached (no FATFS write, rule 22), and a failure
    // like any other, so the B2 backoff spaces the retries out to an hour.
    // The scope shows its axes, as with the map layer off. Two reasons, not
    // one (R2-C3): a no-data tile is the provider's own stand-in; identical
    // non-flat tiles are a strong suspicion, and /metrics should say which.
    if (verdict == TILEG_PLACEHOLDER) {
      Serial.println("[map] provider no-data tile - refused, not cached");
      why = MAPR_PLACEHOLDER;
    } else {
      Serial.println("[map] every tile identical and not open water - refused, not cached");
      why = MAPR_IDENTICAL;
    }
    return false;
  }
  if (ok && verdict != TILEG_OK) { why = MAPR_TILE_FETCH; return false; }
  if (ok) why = MAPR_OK;
  return ok;
}

// Nearest-neighbour resample of the metre-window around home from the mosaic
// into s_back, applying the provider's tone remap, then the blue tint +
// vignette. Outside the scope circle pixels are written 0x0000. Output is
// plain RGB565 (LV_COLOR_16_SWAP 0); the mosaic holds swap565 (what both the
// sprite and logic/tile_decode write), which swap565Luma() reads.
static void resampleAndTint(const MapJob& job, int z, double cxPx, double cyPx) {
  const double latRad = job.lat * M_PI / 180.0;
  const double mpp    = MERC_MPP_Z0 * cos(latRad) / (double)(1 << z);
  const double halfPx = ((double)job.rangeKm * 1000.0) / mpp; // scope radius, mosaic px
  const double step   = (halfPx * 2.0) / (double)MAP_SIZE;    // mosaic px per out px
  const int    ocx    = MAP_W / 2;
  const int    ocy    = MAP_H / 2;
  const float  rIn    = (float)(SCOPE_R - MAP_DIM_FEATHER);
  const float  rOut   = (float)(SCOPE_R + MAP_DIM_FEATHER);
  uint8_t tone[256];                                          // 256 B of task stack
  tileToneLut(kTileTone, tone);

  for (int oy = 0; oy < MAP_H; oy++) {
    const double my = cyPx + ((double)oy + 0.5 - ocy) * step;
    int syi = (int)my;
    if (syi < 0) syi = 0; else if (syi >= MOSAIC_H) syi = MOSAIC_H - 1;
    const uint16_t* srcRow = &s_mosaic[(size_t)syi * MOSAIC_W];
    uint16_t*       dstRow = &s_back[(size_t)oy * MAP_W];
    const int dy = oy - ocy;

    for (int ox = 0; ox < MAP_W; ox++) {
      const int   dx = ox - ocx;
      const float d  = sqrtf((float)(dx * dx + dy * dy));
      const double mx = cxPx + ((double)ox + 0.5 - ocx) * step;
      int sxi = (int)mx;
      if (sxi < 0) sxi = 0; else if (sxi >= MOSAIC_W) sxi = MOSAIC_W - 1;

      int lum = tone[swap565Luma(srcRow[sxi])];
      lum = (lum * TINT_LUM_NUM) / TINT_LUM_DEN;
      if (lum > 255) lum = 255;
      int r = (lum * TINT_R_PCT) / 100 + TINT_R_ADD;
      int g = (lum * TINT_G_PCT) / 100 + TINT_G_ADD;
      int b = (lum * TINT_B_PCT) / 100 + TINT_B_ADD;
      if (b > 255) b = 255;

      // Coverage lens: full brightness inside the range circle, MAP_DIM_PCT
      // outside it, with a short feather across the boundary. The circle then
      // means something — it is the edge of what the receiver can see — and the
      // darkened field is what lets the cards stay opaque on top of the map.
      float k;
      if (d <= rIn)       k = 1.0f - VIGNETTE_STRENGTH * (d * d) / (float)(SCOPE_R * SCOPE_R);
      else if (d >= rOut) k = MAP_DIM_PCT / 100.0f;
      else {
        const float t  = (d - rIn) / (rOut - rIn);           // 0..1 across the edge
        const float in = 1.0f - VIGNETTE_STRENGTH;
        k = in + (MAP_DIM_PCT / 100.0f - in) * t;
      }
      r = (int)((float)r * k);
      g = (int)((float)g * k);
      b = (int)((float)b * k);
      dstRow[ox] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }
  }

  // The bearing scale goes on AFTER the coverage lens, so the ticks are not
  // dimmed by it -- they belong to the instrument, not to the ground.
  bezelRasterise(s_back, MAP_W, MAP_H, ocx, ocy, SCOPE_R);
}

// Body of the fetch task, returning normally on every path so the wrapper is
// the single place that sets the result flags and dies (rule 17), and the TLS
// slot is released exactly once whichever tile the mosaic stopped at.
static bool mapFetchBody() {
  if (!tlsTryAcquire()) {              // one TLS user at a time (heap budget)
    Serial.println("[map] TLS busy - fetch deferred");
    s_reason = MAPR_TLS_BUSY;
    return false;                      // the scheduler's retry path re-requests
  }
  bool tlsHeld = true;
  const MapJob job = s_job;            // snapshot was taken in loop context
  const int z = chooseZoom(job.lat, job.rangeKm);
  s_mosaic = (uint16_t*)heap_caps_malloc(MOSAIC_BUF_BYTES, MALLOC_CAP_SPIRAM);
  // PSRAM, not internal: 4 KB of internal heap held across a TLS session is
  // exactly what tlsGateOpen() exists to protect (rule 11).
  // Whatever the configured format: any tile may turn out to be JPEG.
  s_jpegPool = heap_caps_malloc(kTileJpegPoolBytes, MALLOC_CAP_SPIRAM);
  if (!s_mosaic || !s_jpegPool) {
    Serial.println("[map] mosaic alloc failed - skipping this refresh");
    if (s_mosaic) heap_caps_free(s_mosaic);
    if (s_jpegPool) heap_caps_free(s_jpegPool);
    s_mosaic = nullptr;
    s_jpegPool = nullptr;
    tlsRelease();
    s_reason = MAPR_NO_MEMORY;
    return false;
  }
  Serial.printf("[map] fetch lat=%.4f lon=%.4f range=%dkm -> z%d\n",
                job.lat, job.lon, job.rangeKm, z);
  double cxPx = 0.0, cyPx = 0.0;
  MapReason why = MAPR_TILE_FETCH;
  const bool ok = buildMosaic(job, z, cxPx, cyPx, why, tlsHeld);
  if (tlsHeld) tlsRelease();
  if (ok) resampleAndTint(job, z, cxPx, cyPx);
  heap_caps_free(s_mosaic);            // 1.9 MB back to PSRAM immediately
  s_mosaic = nullptr;
  if (s_jpegPool) heap_caps_free(s_jpegPool);
  s_jpegPool = nullptr;
  s_reason = (uint8_t)why;
  Serial.println(ok ? "[map] stitch complete" : "[map] fetch failed - previous image kept");
  return ok;
}

// Core-0 task: mosaic -> back buffer -> ready flag. Flag order matters:
// stitchedReady is set only after s_back is fully written; the in-flight
// flag is cleared last so mapLoop never swaps under a live task.
// Rule 45: no flash from a task. Every FFat call in this file is a TilePort
// method or mapBegin(), loop context, behind the flash gate (rule 22); the
// fetch path never reaches one, and tests/release/net-task-flash.sh checks
// that in the release ELF.
extern "C" void mapFetchTaskEntry(void*) {
  if (mapFetchBody()) s_stitchedReady = true;
  else s_fetchFailed = true;
  s_fetchInFlight = false;
  netTaskPark(NK_MAP);
}

// ============================================================
//  Loop-context API
// ============================================================

void mapBegin(bool setupDone) {
  s_bufA    = (uint16_t*)heap_caps_malloc(MAP_BUF_BYTES, MALLOC_CAP_SPIRAM);
  s_bufB    = (uint16_t*)heap_caps_malloc(MAP_BUF_BYTES, MALLOC_CAP_SPIRAM);
  // s_mosaic is allocated per fetch and freed again — at 1.9 MB it is not worth
  // holding for the whole session just to re-stitch on a range change.
  s_tileBuf = (uint8_t*)heap_caps_malloc(TILE_BUF_BYTES, MALLOC_CAP_SPIRAM);
  if (!s_bufA || !s_bufB || !s_tileBuf) {
    Serial.println("[map] PSRAM alloc failed - map layer disabled");
    if (s_bufA)    { heap_caps_free(s_bufA);    s_bufA = nullptr; }
    if (s_bufB)    { heap_caps_free(s_bufB);    s_bufB = nullptr; }
    if (s_tileBuf) { heap_caps_free(s_tileBuf); s_tileBuf = nullptr; }
    return;
  }
  s_front = s_bufA;
  s_back  = s_bufB;
  memset(s_front, 0, MAP_BUF_BYTES);
  mapSchedInit(s_sched);

  s_imgDsc.header.always_zero = 0;
  s_imgDsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  s_imgDsc.header.w  = MAP_W;
  s_imgDsc.header.h  = MAP_H;
  s_imgDsc.data_size = MAP_BUF_BYTES;
  s_imgDsc.data      = (const uint8_t*)s_front;

  // One mount decision for all three caches (net/fscache.h). The mount stays
  // at boot even during the first run: rule 38 decides format-or-not before
  // the first mount, and setup() has not returned: lv_timer_handler() does
  // not run again until loop(), so LVGL reads no touch while a format runs.
  s_fsOk = fsCacheMount();              // C13: formats an erased partition only
  // Whatever the mount said, so the HIL can rely on it (code review L).
  if (!setupDone) Serial.println("[map] first run - cache and fetch wait for setup");
  if (s_fsOk && setupDone) {
    const MapLoad got = cacheOpen(g_set.rangeKm);
    if (got != MAPL_MISS)
      mapSchedBootLoaded(s_sched, g_set.rangeKm, g_set.homeLat, g_set.homeLon);
    else                    // the scheduler fetches; it need not reopen the file
      mapSchedBootMissed(s_sched, g_set.rangeKm, g_set.homeLat, g_set.homeLon);
  } else if (s_fsOk) {
    // First run: the home is 0,0 or about to change, so the key plan would
    // only wipe and re-key for a place nobody wants. The scheduler opens the
    // cache on its first pass after the run is done (logic/map_sched).
    mapSchedBootDeferred(s_sched);
  } else {
    Serial.println("[map] FATFS unavailable - map will re-fetch every boot");
  }
  Serial.printf("[map] buffers ready (%u KB PSRAM resident, +%u KB per fetch)\n",
                (unsigned)((MAP_BUF_BYTES * 2 + TILE_BUF_BYTES) / 1024),
                (unsigned)(MOSAIC_BUF_BYTES / 1024));
}

// ---------- MapPort: the scheduler's side effects (loop context) ----------
class TilePort : public MapPort {
 public:
  bool taskInFlight() override { return s_fetchInFlight; }
  bool taskStitched() override { return s_stitchedReady; }
  bool taskFailed() override { return s_fetchFailed; }
  void taskClear() override { s_stitchedReady = false; s_fetchFailed = false; }
  bool spawnFetch(const MapJob& job) override {
    s_job = job;                               // snapshot BEFORE the task exists
    s_fetchInFlight = true;
    if (!netSpawn(NK_MAP, NULL)) {
      s_fetchInFlight = false;
      Serial.println("[map] task spawn failed");
      return false;
    }
    if (job.cacheOnly) Serial.printf("[map] prefetching r%d for cache\n", job.rangeKm);
    return true;
  }
  bool spawnAllowed() override { return netSpawnAllowed(NK_MAP); }
  bool tlsGateOpen() override { return ::tlsGateOpen(); }
  bool cacheHas(int km) override { return ::cacheHas(km); }
  MapLoad cacheLoadFront(int km) override { return cacheLoad(km, s_front); }
  MapLoad cacheOpen(int km) override { return ::cacheOpen(km); }
  void cacheValidateKey() override { ::cacheValidateKey(); }
  // s_job is the job whose pixels are being published (one fetch at a time).
  bool cacheQueueWrite(int km, MapBuf src) override {
    return ::cacheQueueWrite(km, src == MAP_BUF_FRONT ? s_front : s_back,
                             s_job.lat, s_job.lon);
  }
  MapWrite cachePump() override { return cachePumpWrite(); }
  void swapBuffers() override {
    uint16_t* t = s_front;
    s_front = s_back;
    s_back  = t;
    s_imgDsc.data = (const uint8_t*)s_front;
  }
};
static TilePort s_port;

void mapLoop(uint32_t nowMs, bool setupDone) {
  if (!s_bufA) return;                          // boot allocation failed
  MapEnv env;
  env.setupDone = setupDone;
  env.mapEn   = g_set.mapEn;
  env.wifiUp  = g_wifiUp;
  env.fsOk    = s_fsOk;
  env.homeLat = g_set.homeLat;
  env.homeLon = g_set.homeLon;
  env.rangeKm = g_set.rangeKm;
  mapSchedStep(s_sched, env, nowMs, s_port);
}

void mapRequestRefresh() {
  if (!s_bufA) return;
  mapSchedRequestRefresh(s_sched);              // coalesces if a fetch is live
}

const lv_img_dsc_t* mapImage() {
  if (!s_sched.haveImage || !g_set.mapEn) return NULL;
  return &s_imgDsc;
}

uint32_t mapGeneration() {
  return s_sched.generation;
}

MapCredit mapImageCredit() {
  return mapSchedCredit(s_sched);
}

const char* mapStatusReason() {
  switch ((MapReason)s_reason) {
    case MAPR_NONE:        return "none";
    case MAPR_OK:          return "ok";
    case MAPR_TILE_FETCH:  return "tile_fetch_failed";
    case MAPR_DECODE:      return "tile_decode_failed";
    case MAPR_NO_MEMORY:   return "no_memory";
    case MAPR_TLS_BUSY:    return "tls_busy";
    case MAPR_PLACEHOLDER: return "provider_placeholder";
    case MAPR_IDENTICAL:   return "identical_tiles";
  }
  return "?";
}
