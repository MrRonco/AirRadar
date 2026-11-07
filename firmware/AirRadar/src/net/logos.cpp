// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logos.cpp — airline logo fetch/cache. See logos.h for the contract.
//
// Three tiers: RAM slots (fast) -> FATFS /lg/<ICAO> (persistent, 4.2 KB per
// rendered logo against a 9.9 MB partition) -> network fetch (TLS, gated).
// After the first encounter an airline's logo loads from flash in
// milliseconds, forever, with zero network. A gentle prefetcher walks the
// currently visible aircraft so the cache converges on the local traffic mix.
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <FFat.h>
#include <ctype.h>
#include <string.h>
#include "logos.h"
#include "../core/tracks.h"
#include "fscache.h"
#include "../logic/png_check.h"
#include "../logic/logo_policy.h"
#include "../logic/backoff.h"
#include "../logic/crc32.h"
#include "../logic/fetch_budget.h"

// Pinned to a commit (S9): "main" let whoever controls the repository change
// what every device decodes, at any time, with nothing on the device to show it.
static const char     kUrlBase[]     = "https://raw.githubusercontent.com/theqkash/esp32flight-logos/"
                                       AR_LOGO_PACK_SHA "/logos/";
static const char     kFsDir[]       = "/lg";
// Must comfortably exceed the number of distinct airlines visible at once, or
// live entries get evicted and re-fetched. Only OK entries own a 4.2 KB PSRAM
// pixel buffer, so an unused slot costs ~40 bytes of .bss.
static const int      kSlots         = 24;                // LRU-ish ring
static const uint32_t kPrefetchMs    = 6000;              // visible-aircraft walk
static const size_t   kPngMax        = 96 * 1024;         // download cap
static const uint32_t kHttpTimeoutMs = 8000;
static const uint32_t kTlsShutRetryMs = 30000;            // gate shut: back right off
static const size_t   kPixBytes      = LOGO_PX * LOGO_PX * 2;

struct LogoSlot {
  char          key[4];       // ICAO prefix, "" = free
  LogoState     state;
  uint16_t*     pix;          // PSRAM RGB565, allocated on first use
  lv_img_dsc_t  dsc;
  uint32_t      lastUse;
  bool          needsSave;    // fetched, not yet persisted (see kFsWriteGapMs)
  Backoff       bad;          // armed by bodies that are not a usable logo
};
static LogoSlot s_slots[kSlots];

static volatile bool s_fetching = false;
static char s_reqKey[4] = "";               // loop-context queue (single slot)
static char s_jobKey[4] = "";               // task-owned copy
static int  s_jobSlot   = -1;
static volatile bool     s_resReady = false;
static volatile LogoState s_resState = LOGO_MISS;
static volatile bool     s_resBad   = false;   // task: the body was not a logo
static uint8_t* s_png = nullptr;            // task-only download buffer

// ---------- slot management (loop context) ----------
static int slotFind(const char* key) {
  for (int i = 0; i < kSlots; i++)
    if (!strcmp(s_slots[i].key, key)) return i;
  return -1;
}

static int slotAlloc() {
  int best = 0;
  uint32_t oldest = UINT32_MAX;
  for (int i = 0; i < kSlots; i++) {
    if (!s_slots[i].key[0]) return i;
    if (s_slots[i].lastUse < oldest) { oldest = s_slots[i].lastUse; best = i; }
  }
  return best;                              // evict least-recently-used
}

static volatile uint32_t s_retryAfterMs = 0;   // cooldown after transient failure
static bool     s_fsOk = false;                // FATFS cache mounted
static int      s_fsCount = 0;                 // files in /lg, counted at boot
static uint8_t* s_fileBuf = nullptr;           // header + pixels, one write
static uint32_t s_lastPrefetchMs = 0;

// ---------- persistent tier (loop context only) ----------
void logosBegin() {
  // First boot on an erased partition formats it (a few seconds, once ever);
  // a filesystem that fails to mount is never formatted (net/fscache.h).
  s_fsOk = fsCacheMount();                    // C13: formats an erased partition only
  if (!s_fsOk) { Serial.println("[logo] FATFS mount failed - no persistent cache"); return; }
  if (!FFat.exists(kFsDir)) FFat.mkdir(kFsDir);
  // Counted once, read-only, so the AR_LOGO_FS_MAX cap needs no per-save scan.
  File d = FFat.open(kFsDir);
  if (d && d.isDirectory()) {
    while (d.getNextFileName().length()) s_fsCount++;
  }
  if (d) d.close();
  Serial.printf("[logo] FATFS cache up (%d logos, %u KB free)\n", s_fsCount,
                (unsigned)(FFat.freeBytes() / 1024));
}

static void fsPathFor(const char* key, char* out, size_t cap) {
  snprintf(out, cap, "%s/%s", kFsDir, key);
}

static const size_t kFileBytes = kLogoHdrBytes + kPixBytes;

// Try to fill a slot's pixels from flash. Loop context; ~ms for 4.2 KB.
// The header must carry today's recipe and the pixels' CRC (rule 24, C4): a
// v7.2.6 file has no header and may hold a chip drawn from a failed decode.
// A mismatch is NOT removed -- that would be a flash write (rule 22); the
// refetched logo overwrites it in place, and eviction reclaims the rest.
static bool fsLoad(const char* key, uint16_t* pix) {
  if (!s_fsOk) return false;
  char path[16];
  fsPathFor(key, path, sizeof(path));
  File f = FFat.open(path, FILE_READ);
  if (!f) return false;
  uint8_t hdr[kLogoHdrBytes];
  bool ok = (f.size() == kFileBytes) &&
            (f.read(hdr, sizeof(hdr)) == sizeof(hdr)) &&
            (f.read((uint8_t*)pix, kPixBytes) == kPixBytes);
  f.close();
  return ok && logoHdrMatches(hdr, AR_LOGO_RECIPE, LOGO_PX,
                              crc32Update(0, (const uint8_t*)pix, kPixBytes));
}

// Flash writes starve the panel DMA. Flash and PSRAM share the MSPI bus, and
// CONFIG_SPI_FLASH_AUTO_SUSPEND is NOT enabled in the prebuilt arduino-esp32
// libraries (verified in the shipped sdkconfig), so a write cannot be suspended
// to let cache traffic through. /api/stalls measured 222 ms of blocked bus for
// one 2,592-byte logo, with zero pixels flushed -- the whole screen shakes and
// no repaint metric can see it, which is why this survived six hypotheses.
//
// Nothing here can make a write cheap, so the only lever is how OFTEN. Saves are
// marked on the slot and drained at most one per kFsWriteGapMs, turning a burst
// of new airlines into occasional isolated blips instead of a run of shakes.
// The rate decays naturally: an ICAO is written once, ever.
static const uint32_t kFsWriteGapMs = 45000;
static uint32_t s_lastFsWrite = 0;

// Persist freshly fetched pixels. Loop context (keeps FATFS single-threaded).
// Header and pixels go out as ONE write from one buffer, so the recipe tag
// costs no extra flash operation.
static bool fsSave(const char* path, const char* key, const uint16_t* pix) {
  if (!s_fsOk) return false;
  if (!s_fileBuf) s_fileBuf = (uint8_t*)heap_caps_malloc(kFileBytes, MALLOC_CAP_SPIRAM);
  if (!s_fileBuf) { Serial.println("[logo] file buf alloc failed"); return false; }
  logoHdrEncode(s_fileBuf, AR_LOGO_RECIPE, LOGO_PX,
                crc32Update(0, (const uint8_t*)pix, kPixBytes));
  memcpy(s_fileBuf + kLogoHdrBytes, pix, kPixBytes);
  File f = FFat.open(path, FILE_WRITE);
  if (!f) { Serial.printf("[logo] fs write open failed %s\n", path); return false; }
  size_t w = f.write(s_fileBuf, kFileBytes);
  f.close();
  // A short file fails fsLoad's size test, so it is left for the next save to
  // overwrite rather than spending a second write removing it.
  if (w != kFileBytes) { Serial.printf("[logo] fs write short %s\n", path); return false; }
  Serial.printf("[logo] cached %s to flash\n", key);
  return true;
}

static bool isLiveKey(const char* name) {
  for (int i = 0; i < kSlots; i++)
    if (s_slots[i].key[0] && s_slots[i].state == LOGO_OK && !strcmp(s_slots[i].key, name))
      return true;
  return false;
}

// /lg is full: remove one file that no RAM slot is showing. Directory order
// on FAT is creation order, so this is roughly oldest-first.
static bool fsEvictOne() {
  File d = FFat.open(kFsDir);
  if (!d || !d.isDirectory()) { if (d) d.close(); return false; }
  char victim[24] = "";
  for (;;) {
    String n = d.getNextFileName();
    if (!n.length()) break;
    const int slash = n.lastIndexOf('/');
    const String base = slash >= 0 ? n.substring(slash + 1) : n;
    if (isLiveKey(base.c_str())) continue;
    snprintf(victim, sizeof(victim), "%s/%s", kFsDir, base.c_str());
    break;
  }
  d.close();
  if (!victim[0]) return false;
  const bool ok = FFat.remove(victim);
  Serial.printf("[logo] cache full: evicted %s (%s)\n", victim, ok ? "ok" : "failed");
  return ok;
}

bool logosIcaoFromFlight(const char* flight, char out[4]) {
  out[0] = 0;
  if (!flight) return false;
  if (!isalpha((unsigned char)flight[0]) || !isalpha((unsigned char)flight[1]) ||
      !isalpha((unsigned char)flight[2]) || !isdigit((unsigned char)flight[3]))
    return false;
  for (int i = 0; i < 3; i++) out[i] = (char)toupper((unsigned char)flight[i]);
  out[3] = 0;
  return true;
}

// ---------- fetch task (core 0) ----------
// Returns HTTP code (200/404/...) or negative on transport failure.
static int fetchPngCode(const char* key, size_t* outLen, int* outClen) {
  *outLen = 0;
  *outClen = -1;
  if (!s_png) {
    s_png = (uint8_t*)heap_caps_malloc(kPngMax, MALLOC_CAP_SPIRAM);
    if (!s_png) { Serial.println("[logo] png buf alloc failed"); return -1; }
  }
  char url[128];
  snprintf(url, sizeof(url), "%s%s.png", kUrlBase, key);
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(kHttpTimeoutMs);
  http.useHTTP10(true);                     // no chunked bodies: Content-Length or EOF
  if (!http.begin(client, url)) return -1;
  http.addHeader("User-Agent", AR_USER_AGENT);
  int code = http.GET();
  if (code != 200) {
    http.end();
    if (code != 404)                        // 404 = airline simply not in the pack
      Serial.printf("[logo] %s -> HTTP %d\n", key, code);
    return code;
  }
  int clen = http.getSize();
  *outClen = clen;
  if (clen >= (int)kPngMax) { http.end(); return 200; }   // verdict: too big
  WiFiClient* st = http.getStreamPtr();
  size_t total = 0;
  // C8: 3 s idle as before, plus an overall deadline -- a drip of one byte
  // every 2 s used to hold the TLS slot until the 96 KB cap filled.
  FetchBudget b;
  budgetStart(b, millis(), AR_LOGO_BODY_MS, 3000, kPngMax);
  while (http.connected() && (clen < 0 || (int)total < clen) &&
         budgetCheck(b, millis()) == BUDGET_OK) {
    size_t avail = st->available();
    if (avail) {
      size_t room = kPngMax - total;
      if (avail > room) avail = room;
      int r = st->readBytes(s_png + total, avail);
      if (r > 0) { total += (size_t)r; budgetGot(b, millis(), (size_t)r); }
    } else {
      delay(4);
    }
  }
  http.end();
  *outLen = total;                          // logoBodyVerdict judges it
  return 200;
}

static void logoTask(void*) {
  // TLS gate: never contend with the aircraft feed / map / route fetches —
  // that contention starved mbedTLS and stalled the whole data pipeline.
  if (!tlsTryAcquire()) {
    s_resState = LOGO_UNKNOWN;              // not an answer: retry later
    s_resBad = false;
    s_retryAfterMs = millis() + 3000;
    s_resReady = true;
    s_fetching = false;
    vTaskDelete(NULL);
    return;
  }
  LogoState result = LOGO_MISS;
  int code = -1, clen = -1;
  size_t len = 0;
  if (WiFi.status() == WL_CONNECTED) code = fetchPngCode(s_jobKey, &len, &clen);
  tlsRelease();
  // Never hand the decoder an unvalidated body: lgfx_pngle's 32-bit stride
  // wraps on a crafted IHDR (security review S2), and this body comes from a
  // third-party repository over setInsecure() TLS. And a body is a logo only
  // if it arrived whole (C4: v7.2.6 took any 100+ bytes).
  const PngCheck pc = (code == 200 && len)
      ? pngCheck(s_png, len, AR_LOGO_PNG_MAX_PX, AR_LOGO_PNG_MAX_PX, nullptr)
      : PNG_TOO_SHORT;
  LogoVerdict v = logoBodyVerdict(code, clen, len, kPngMax, pc);
  if (code == 200 && v != LOGOV_OK)
    Serial.printf("[logo] %s rejected: %s (%u of %d B)\n", s_jobKey, pngCheckName(pc),
                  (unsigned)len, clen);
  bool bad = (v == LOGOV_BAD);
  if (v == LOGOV_OK) {
    // Decode + downscale 90 -> 46 into an offscreen sprite, then copy pixels.
    LGFX_Sprite spr(nullptr);
    spr.setColorDepth(16);
    spr.setPsram(true);
    if (spr.createSprite(LOGO_PX, LOGO_PX)) {
      spr.fillScreen(0xFFFF);               // logos ship on a white chip
      float sc = (float)LOGO_PX / 90.0f;
      // C4: the result was ignored, so a failed decode became a blank chip
      // marked LOGO_OK and written to flash for good.
      if (spr.drawPng(s_png, len, 0, 0, LOGO_PX, LOGO_PX, 0, 0, sc, sc)) {
        LogoSlot& sl = s_slots[s_jobSlot];  // pix ptr prepared in loop context
        // Sprite buffers are swap565; store plain RGB565 for LVGL (swap=0).
        const uint16_t* src = (const uint16_t*)spr.getBuffer();
        for (int i = 0; i < LOGO_PX * LOGO_PX; i++)
          sl.pix[i] = __builtin_bswap16(src[i]);
        result = LOGO_OK;
      } else {
        Serial.printf("[logo] %s decode failed\n", s_jobKey);
        bad = true;
      }
      spr.deleteSprite();
    } else {
      Serial.println("[logo] sprite alloc failed");
      v = LOGOV_TRANSIENT;
    }
  }
  if (result != LOGO_OK && v != LOGOV_MISS) {
    // Not an answer about the airline: DON'T negative-cache -- an American
    // Airlines logo shouldn't vanish forever because one fetch hiccuped. A bad
    // body also backs this airline off (loop side), so it is not re-fetched
    // every few seconds either.
    result = LOGO_UNKNOWN;
    s_retryAfterMs = millis() + 5000;
  }                                          // 404 stays LOGO_MISS (permanent)
  s_resBad = bad;
  s_resState = result;
  s_resReady = true;                        // consumed by logosLoop
  s_fetching = false;
  vTaskDelete(NULL);
}

// ---------- public API (loop context) ----------
void logosRequest(const char* icao3) {
  if (!icao3 || strlen(icao3) != 3) return;
  if ((int32_t)(millis() - s_retryAfterMs) < 0) return;   // transient cooldown
  int i = slotFind(icao3);
  if (i >= 0 && s_slots[i].state != LOGO_UNKNOWN) return; // OK/MISS/PENDING: done
  if (i >= 0 && !backoffReady(s_slots[i].bad, millis())) return;   // bad body
  if (s_reqKey[0] || s_fetching) return;    // one in flight; retried next tick
  strlcpy(s_reqKey, icao3, sizeof(s_reqKey));
}

LogoState logosGet(const char* icao3, const lv_img_dsc_t** out) {
  if (out) *out = nullptr;
  if (!icao3 || !icao3[0]) return LOGO_MISS;
  int i = slotFind(icao3);
  if (i < 0) return LOGO_UNKNOWN;
  s_slots[i].lastUse = millis();
  if (s_slots[i].state == LOGO_OK && out) *out = &s_slots[i].dsc;
  return s_slots[i].state;
}

void logosLoop(uint32_t nowMs) {
  // Land a finished fetch (and persist wins to flash — loop context keeps
  // FATFS access single-threaded).
  if (s_resReady) {
    s_resReady = false;
    if (s_jobSlot >= 0) {
      LogoSlot& sl = s_slots[s_jobSlot];
      sl.state = s_resState;
      // Do NOT write here -- mark it, and let the gate below pick the moment.
      if (s_resState == LOGO_OK) { sl.needsSave = true; backoffReset(sl.bad); }
      else if (s_resBad) backoffFail(sl.bad, nowMs);
    }
    s_jobSlot = -1;
  }

  // Drain at most one pending save per gap, oldest-used first so a slot cannot
  // be evicted before it is ever persisted.
  // ...and never within AR_FS_WRITE_GUARD_MS of a route flush or a map chunk
  // (R2-C8): the logo is optional, so it is the one that waits.
  if (s_fsOk && (uint32_t)(nowMs - s_lastFsWrite) >= kFsWriteGapMs && fsFlashQuiet(nowMs)) {
    int pick = -1;
    for (int i = 0; i < kSlots; i++)
      if (s_slots[i].needsSave && s_slots[i].key[0] && s_slots[i].pix &&
          (pick < 0 || s_slots[i].lastUse < s_slots[pick].lastUse))
        pick = i;
    if (pick >= 0) {
      char path[16];
      fsPathFor(s_slots[pick].key, path, sizeof(path));
      const bool exists = FFat.exists(path);         // a read, not a write
      // One FATFS operation per gap, whichever it is (rule 22): when /lg is
      // full the eviction takes this gap and the save waits for the next.
      switch (logoFsNextOp(s_fsCount, AR_LOGO_FS_MAX, true, exists)) {
        case LOGOFS_SAVE:
          if (fsSave(path, s_slots[pick].key, s_slots[pick].pix) && !exists) s_fsCount++;
          s_slots[pick].needsSave = false;           // a failed save is not retried
          s_lastFsWrite = nowMs;
          fsFlashNote(nowMs);
          break;
        case LOGOFS_EVICT:
          if (fsEvictOne()) s_fsCount--;
          else s_slots[pick].needsSave = false;      // nothing evictable: RAM only
          s_lastFsWrite = nowMs;
          fsFlashNote(nowMs);
          break;
        case LOGOFS_NONE:
          break;
      }
    }
  }

  // Prefetch: every kPrefetchMs, queue one visible airline whose logo we
  // don't have yet. With the flash tier this converges to "everything the
  // local sky ever shows loads instantly".
  if (!s_reqKey[0] && !s_fetching && g_wifiUp &&
      (int32_t)(nowMs - s_lastPrefetchMs) > (int32_t)kPrefetchMs) {
    s_lastPrefetchMs = nowMs;
    // Pass 1: mark every visible airline as recently used. lastUse was only
    // ever touched for the SELECTED aircraft, so prefetched entries were always
    // the LRU victim — and evicting a LOGO_MISS throws away the "this airline
    // has no logo" record, which means the next prefetch re-fetches it and
    // takes another 404 over TLS. That churn is pure leaked heap.
    for (int i = 0; i < g_orderN; i++) {
      char icao[4];
      if (!logosIcaoFromFlight(g_tracks[g_orderIdx[i]].flight, icao)) continue;
      int s = slotFind(icao);
      if (s >= 0) s_slots[s].lastUse = nowMs;
    }
    // Pass 2: request the first visible airline we still know nothing about.
    for (int i = 0; i < g_orderN; i++) {
      char icao[4];
      if (!logosIcaoFromFlight(g_tracks[g_orderIdx[i]].flight, icao)) continue;
      int s = slotFind(icao);
      if (s >= 0 && s_slots[s].state != LOGO_UNKNOWN) continue;
      if (s >= 0 && !backoffReady(s_slots[s].bad, nowMs)) continue;   // bad body
      logosRequest(icao);
      break;                            // one per interval — stay gentle
    }
  }
  // Launch the queued request. Reuse the key's existing slot (UNKNOWN retry)
  // so a retried airline never occupies two cache entries.
  if (s_reqKey[0] && !s_fetching && g_wifiUp) {
    int slot = slotFind(s_reqKey);
    if (slot < 0) slot = slotAlloc();
    LogoSlot& sl = s_slots[slot];
    if (!sl.pix) {
      sl.pix = (uint16_t*)heap_caps_malloc(kPixBytes, MALLOC_CAP_SPIRAM);
      if (!sl.pix) { Serial.println("[logo] pix alloc failed"); s_reqKey[0] = 0; return; }
    }
    if (strcmp(sl.key, s_reqKey) != 0) {     // a new airline in this slot
      backoffInit(sl.bad, AR_LOGO_BAD_BACKOFF_MS, AR_LOGO_BAD_BACKOFF_CAP_MS);
      sl.needsSave = false;
    }
    strlcpy(sl.key, s_reqKey, sizeof(sl.key));
    sl.state   = LOGO_PENDING;
    sl.lastUse = millis();
    memset(&sl.dsc, 0, sizeof(sl.dsc));
    sl.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    sl.dsc.header.w  = LOGO_PX;
    sl.dsc.header.h  = LOGO_PX;
    sl.dsc.data_size = kPixBytes;
    sl.dsc.data      = (const uint8_t*)sl.pix;

    // Persistent tier: flash hit means no task, no network, ~instant. This
    // still works with the TLS gate shut — which is why logos keep appearing
    // when routes and weather do not.
    if (fsLoad(sl.key, sl.pix)) {
      sl.state = LOGO_OK;
      s_reqKey[0] = 0;
      return;
    }

    // Network tier: check the gate HERE. logoTask used to spawn a 12 KB
    // internal stack, discover the gate was shut, and die — several times a
    // minute, burning the very heap the gate protects.
    if (!tlsGateOpen()) {
      sl.state = LOGO_UNKNOWN;                 // not an answer: retry later
      s_retryAfterMs = millis() + kTlsShutRetryMs;
      s_reqKey[0] = 0;
      return;
    }

    strlcpy(s_jobKey, s_reqKey, sizeof(s_jobKey));
    s_jobSlot  = slot;
    s_reqKey[0] = 0;
    s_fetching = true;
    if (xTaskCreatePinnedToCore(logoTask, "logo", AR_NET_TASK_STACK,
                                NULL, 1, NULL, 0) != pdPASS) {
      s_fetching = false;
      sl.state = LOGO_UNKNOWN;              // retry on a later request
      Serial.println("[logo] task spawn failed");
    }
  }
}
