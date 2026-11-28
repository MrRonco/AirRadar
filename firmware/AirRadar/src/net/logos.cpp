// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logos.cpp — airline logo fetch/cache. See logos.h for the contract.
//
// Two tiers: RAM slots (fast) -> network fetch (TLS, gated). A gentle
// prefetcher walks the currently visible aircraft so the slots converge on
// the local traffic mix, and a 404 is remembered (LOGO_MISS) so it is never
// asked again this boot.
//
// No flash tier since v7.3.0. Every FATFS write blocks the MSPI bus for
// 150-330 ms and the whole screen shakes (rule 22); v7.3.0's own header check
// rejected every v7.2.6 /lg/ file, so a 21 h soak re-saved them and shook 16
// times. The cost is one fetch per airline per boot, at one per kPrefetchMs.
// The old /lg/ files stay on the partition as dead bytes: deleting them is a
// flash write too (config.h, next to AR_LOGO_PACK_SHA).
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ctype.h>
#include <string.h>
#include "logos.h"
#include "net_busy.h"
#include "net_tasks.h"
#include "../core/tracks.h"
#include "../logic/png_check.h"
#include "../logic/logo_policy.h"
#include "../logic/backoff.h"
#include "../logic/fetch_budget.h"
#include "deadline_client.h"
#include "../logic/logo_slots.h"

// Pinned to a commit (S9): "main" let whoever controls the repository change
// what every device decodes, at any time, with nothing on the device to show it.
static const char     kUrlBase[]     = "https://raw.githubusercontent.com/theqkash/esp32flight-logos/"
                                       AR_LOGO_PACK_SHA "/logos/";
// Must comfortably exceed the number of distinct airlines visible at once, or
// live entries get evicted and re-fetched. Only OK entries own a 2.6 KB PSRAM
// pixel buffer (LOGO_PX^2 RGB565), so an unused slot costs ~40 bytes of .bss.
static const int      kSlots         = 24;                // LRU-ish ring
static const uint32_t kPrefetchMs    = 6000;              // visible-aircraft walk
static const size_t   kPngMax        = 96 * 1024;         // download cap
static const uint32_t kHttpTimeoutMs = 8000;
static const uint32_t kTlsShutRetryMs = 30000;            // gate shut: back right off
static const uint32_t kSpawnFailRetryMs = 5000;           // no task or no PSRAM (SEC-L1)
static const size_t   kPixBytes      = LOGO_PX * LOGO_PX * 2;

// Who owns each slot -- key, state, LRU touch, bad-body backoff -- is
// logic/logo_slots (host-tested); the pixels and their descriptor are here.
// s_ent[i] and s_pix[i] are the same slot.
struct LogoPix {
  uint16_t*     pix;          // PSRAM RGB565, allocated on first use
  lv_img_dsc_t  dsc;
};
static LogoEntry s_ent[kSlots];
static LogoPix   s_pix[kSlots];
static bool      s_entInit = false;

static volatile bool s_fetching = false;
bool logosFetching() { return s_fetching; }
static char s_reqKey[4] = "";               // loop-context queue (single slot)
static char s_jobKey[4] = "";               // task-owned copy
static int  s_jobSlot   = -1;
static volatile bool     s_resReady = false;
static volatile LogoState s_resState = LOGO_MISS;
static volatile bool     s_resBad   = false;   // task: the body was not a logo
static uint8_t* s_png = nullptr;            // task-only download buffer

// ---------- slot management (loop context) ----------
static int slotFind(const char* key) {
  if (!s_entInit) { logoEntriesInit(s_ent, kSlots); s_entInit = true; }
  return logoFind(s_ent, kSlots, key);
}

static volatile uint32_t s_retryAfterMs = 0;   // cooldown after transient failure
static uint32_t s_lastPrefetchMs = 0;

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
  DeadlineClient<WiFiClientSecure> client;   // review round 1, security M3
  client.setInsecure();
  client.setHandshakeTimeout(AR_TLS_HANDSHAKE_S);   // the core's default is 120 s
  HTTPClient http;
  http.setTimeout(kHttpTimeoutMs);
  http.useHTTP10(true);                     // no chunked bodies: Content-Length or EOF
  if (!http.begin(client, url)) return -1;
  http.addHeader("User-Agent", AR_USER_AGENT);
  client.armDeadlineOnConnect(AR_FETCH_HEAD_MS, AR_FETCH_HEAD_MAX_BYTES);
  int code = http.GET();
  if (client.deadlinePassed()) Serial.printf("[logo] %s: headers cut off at the deadline\n", key);
  client.disarmDeadline();                  // the body has its own budget below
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

// Rule 45: nothing here may touch flash (loop() owns NVS and the filesystem;
// v7.3.0 keeps logos in RAM only). Both exits park; loop() reaps the task.
extern "C" void logoTaskEntry(void*) {
  // TLS gate: never contend with the aircraft feed / map / route fetches —
  // that contention starved mbedTLS and stalled the whole data pipeline.
  if (!tlsTryAcquire()) {
    s_resState = LOGO_UNKNOWN;              // not an answer: retry later
    s_resBad = false;
    s_retryAfterMs = millis() + 3000;
    s_resReady = true;
    s_fetching = false;
    netTaskPark(NK_LOGO);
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
      // marked LOGO_OK (and, before v7.3.0, written to flash for good).
      if (spr.drawPng(s_png, len, 0, 0, LOGO_PX, LOGO_PX, 0, 0, sc, sc)) {
        LogoPix& sl = s_pix[s_jobSlot];     // pix ptr prepared in loop context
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
  netTaskPark(NK_LOGO);
}

// ---------- public API (loop context) ----------
void logosRequest(const char* icao3) {
  if (!icao3 || strlen(icao3) != 3) return;
  if ((int32_t)(millis() - s_retryAfterMs) < 0) return;   // transient cooldown
  int i = slotFind(icao3);
  if (i >= 0 && s_ent[i].state != LOGO_UNKNOWN) return;   // OK/MISS/PENDING: done
  if (i >= 0 && !backoffReady(s_ent[i].bad, millis())) return;   // bad body
  if (s_reqKey[0] || s_fetching) return;    // one in flight; retried next tick
  strlcpy(s_reqKey, icao3, sizeof(s_reqKey));
}

LogoState logosGet(const char* icao3, const lv_img_dsc_t** out) {
  if (out) *out = nullptr;
  if (!icao3 || !icao3[0]) return LOGO_MISS;
  int i = slotFind(icao3);
  if (i < 0) return LOGO_UNKNOWN;
  s_ent[i].lastUse = millis();
  if (s_ent[i].state == LOGO_OK && out) *out = &s_pix[i].dsc;
  return s_ent[i].state;
}

// logoLaunch()'s side effects, asked in this order: gate, buffer, task.
// Loop context. The task is created before the slot is claimed, which is
// safe because the task only ever writes s_pix[s_jobSlot].pix and reports
// through s_resReady, which this same loop pass cannot consume until later.
class LogoTilePort : public LogoLaunchPort {
 public:
  // Check the gate HERE, not in the task: the logo task used to spawn a 12 KB
  // internal stack, find the gate shut and die, several times a minute,
  // burning the very heap the gate protects (rule 11).
  bool gateOpen() override { return ::tlsGateOpen(); }
  bool pixReady(int slot) override {
    if (!s_pix[slot].pix)
      s_pix[slot].pix = (uint16_t*)heap_caps_malloc(kPixBytes, MALLOC_CAP_SPIRAM);
    return s_pix[slot].pix != nullptr;
  }
  bool spawn(int slot) override {
    strlcpy(s_jobKey, s_reqKey, sizeof(s_jobKey));
    s_jobSlot  = slot;
    s_fetching = true;
    if (netSpawn(NK_LOGO, NULL)) return true;
    s_fetching = false;
    s_jobSlot  = -1;
    return false;
  }
};

void logosLoop(uint32_t nowMs) {
  // Land a finished fetch.
  if (s_resReady) {
    s_resReady = false;
    if (s_jobSlot >= 0) {
      LogoEntry& sl = s_ent[s_jobSlot];
      sl.state = s_resState;
      if (s_resState == LOGO_OK) backoffReset(sl.bad);
      else if (s_resBad) backoffFail(sl.bad, nowMs);
    }
    s_jobSlot = -1;
  }

  // Prefetch: every kPrefetchMs, queue one visible airline whose logo we
  // don't have yet, so the slots converge on what the local sky shows.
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
      if (s >= 0) s_ent[s].lastUse = nowMs;
    }
    // Pass 2: request the first visible airline we still know nothing about.
    for (int i = 0; i < g_orderN; i++) {
      char icao[4];
      if (!logosIcaoFromFlight(g_tracks[g_orderIdx[i]].flight, icao)) continue;
      int s = slotFind(icao);
      if (s >= 0 && s_ent[s].state != LOGO_UNKNOWN) continue;
      if (s >= 0 && !backoffReady(s_ent[s].bad, nowMs)) continue;   // bad body
      logosRequest(icao);
      break;                            // one per interval — stay gentle
    }
  }
  // Launch the queued request (logic/logo_slots logoLaunch): the TLS gate,
  // then the pixel buffer, then the task -- and only a created task takes
  // the slot. Every refusal leaves every slot as it was (SEC-M1: the gate
  // used to be asked after the LRU victim had been overwritten) and sets a
  // cooldown (SEC-L1). An UNKNOWN retry reuses its own slot.
  // Rule 45: the two-task cap is asked first. Deferred, the whole block is
  // skipped: s_reqKey stays queued, no slot or cooldown changes, and the
  // next pass asks again.
  if (s_reqKey[0] && !s_fetching && g_wifiUp && netSpawnAllowed(NK_LOGO)) {
    slotFind("");                                // the table is initialised
    LogoTilePort port;
    int slot = -1;
    const uint32_t t = millis();
    const LogoLaunch r = logoLaunch(s_ent, kSlots, s_reqKey, t, port, AR_LOGO_BAD_BACKOFF_MS,
                                    AR_LOGO_BAD_BACKOFF_CAP_MS, &slot);
    const uint32_t wait = logoLaunchRetryMs(r, kTlsShutRetryMs, kSpawnFailRetryMs);
    if (wait) s_retryAfterMs = t + wait;
    if (r == LOGOL_NO_PIX) Serial.println("[logo] pix alloc failed");
    if (r == LOGOL_SPAWN_FAILED) Serial.println("[logo] task spawn failed");
    if (r == LOGOL_STARTED) {
      LogoPix& px = s_pix[slot];
      memset(&px.dsc, 0, sizeof(px.dsc));
      px.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
      px.dsc.header.w  = LOGO_PX;
      px.dsc.header.h  = LOGO_PX;
      px.dsc.data_size = kPixBytes;
      px.dsc.data      = (const uint8_t*)px.pix;
    }
    s_reqKey[0] = 0;                             // retried by a later request
  }
}
