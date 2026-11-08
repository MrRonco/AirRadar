// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// enrich.cpp — keyless enrichment lookups: weather (Open-Meteo), ISS
// (open-notify), route (adsbdb).
//
// Each lookup runs as its own short-lived task on core 0 with its own
// in-progress volatile flag and a job snapshot captured in loop context.
// Tasks only write g_wx / g_iss / g_routeRes* under g_dataMux (ready flag
// last) and end by clearing their busy flag + vTaskDelete(NULL).
// No LVGL, no g_tracks access from tasks (enrichApplyRoute is loop-context).
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <ctype.h>
#include <esp_heap_caps.h>
#include <FFat.h>
#include "enrich.h"
#include "../core/tracks.h"
#include "logos.h"                             // logosIcaoFromFlight: airline test
#include "deadline_stream.h"
#include "fscache.h"
#include "../logic/route_table.h"

// ---------- file-local constants ----------
static const uint32_t kHttpTimeoutMs = 8000;   // internet convention (8..12 s)
static const int      kIssFailLimit  = 3;      // consecutive fails -> invalidate
static const size_t   kWxDocBytes    = 1536;   // Open-Meteo "current" payload
static const size_t   kIssDocBytes   = 1024;   // open-notify payload
static const size_t   kRouteDocBytes = 2048;   // adsbdb filtered payload (v6-proven)
static const size_t   kUrlMax        = 240;
static const uint32_t kTlsRetryMs    = 30000;  // re-arm delay when the TLS gate is shut

// ============================================================
//  Persistent route cache
// ============================================================
// A callsign's route does not change, so asking adsbdb for it more than once
// is waste — and worse, it makes routes hostage to internal heap: once free
// heap falls under AR_TLS_HEAP_FLOOR the gate shuts and every lookup is shed,
// which is why the origin/destination row kept going blank an hour into a
// boot. Cached routes need no network, no TLS and no heap, so they survive
// both the gate closing and a reboot.
//
// One flat table in PSRAM, mirrored to /rt/tbl. 192 x 48 B = 9 KB.
//
// LOOP CONTEXT ONLY (security review C6). The route task used to store into
// this table itself, unlocked, on core 0 while loop() searched and flushed it;
// it now posts its answer through g_routeRes* and enrichApplyRoute() stores
// it. See logic/route_table.h.
static const int    kRouteMax     = 192;
static const char   kRouteFile[]  = "/rt/tbl";
// When to write it: config.h AR_ROUTE_FLUSH_* (each write stalls the LCD DMA
// ~327 ms, so as rarely as a power cut can afford).
static const RouteFlushTimes kRouteFlush = {AR_ROUTE_FLUSH_QUIET_MS, AR_ROUTE_FLUSH_MAX_MS,
                                            AR_ROUTE_FLUSH_RETRY_MS, AR_ROUTE_FLUSH_MIN_GAP_MS};
static_assert(AR_ROUTE_FLUSH_RETRY_MS <= AR_ROUTE_FLUSH_QUIET_MS &&
              AR_ROUTE_FLUSH_QUIET_MS <= AR_ROUTE_FLUSH_MIN_GAP_MS &&
              AR_ROUTE_FLUSH_MIN_GAP_MS <= AR_ROUTE_FLUSH_MAX_MS,
              "route flush: retry <= quiet <= gap <= bound");
static RouteTable   s_routes      = {};
static bool         s_rtFsOk      = false;

void enrichRouteCacheBegin() {
  RouteRec* recs = (RouteRec*)heap_caps_calloc(kRouteMax, sizeof(RouteRec), MALLOC_CAP_SPIRAM);
  if (!recs) { Serial.println("[route] cache alloc failed"); return; }
  routeTableInit(s_routes, recs, kRouteMax);
  s_rtFsOk = fsCacheMount();                 // C13: formats an erased partition only
  if (!s_rtFsOk) return;
  if (!FFat.exists("/rt")) FFat.mkdir("/rt");
  File f = FFat.open(kRouteFile, FILE_READ);
  if (!f) return;
  int n = f.size() / sizeof(RouteRec);
  if (n > kRouteMax) n = kRouteMax;
  // A short read (power cut mid-flush) keeps only the records that arrived
  // whole; the sanitiser then terminates every field and drops what
  // routeStore() could never have written (C6: loaded with no validation).
  const int got = n > 0 ? (int)(f.read((uint8_t*)recs, n * sizeof(RouteRec)) / sizeof(RouteRec)) : 0;
  f.close();
  const int kept = routeLoadSanitize(s_routes, got);
  Serial.printf("[route] %d cached routes loaded (%d dropped)\n", kept, got - kept);
}

// Loop context. Batched: a flash write stalls the LCD DMA, so the whole table
// goes in one write, rarely, rather than one per newly seen callsign.
// One write, rarely -- NOT chunked. Chunking was tried and measured worse.
//
// Flash writes disable the cache, and flash shares the MSPI bus with PSRAM, so
// the LCD DMA starves for the duration: /api/stalls caught this at 327 ms with
// zero pixels flushed, which is invisible to every repaint metric. The obvious
// fix, copying the chunked pattern from maptiles.cpp, BACKFIRED: per-write cost
// here is ~150 ms almost regardless of size, because it is sector erase and FAT
// metadata rather than bytes, so five 2 KB writes cost more than one 9 KB write
// (measured: 158+146+... vs 327). Chunking pays off for the map only because
// its write is 750 KB, where size genuinely dominates.
//
// The lever that works at this size is FREQUENCY. The table exists purely to
// survive a reboot, so flushing it every minute bought nothing and cost a
// visible stall every minute.
//
// So it is written after 15 min with no new route (AR_ROUTE_FLUSH_QUIET_MS)
// and at least an hour after the last good write (AR_ROUTE_FLUSH_MIN_GAP_MS),
// or 4 h after the first unsaved route (AR_ROUTE_FLUSH_MAX_MS), whichever
// comes first. In steady traffic a new route arrives every few route-walk
// passes, so only the bound fires: one stall per 4 h; sparse traffic gets at
// most one an hour. v7.2.6 had the quiet period alone, and a busy day never
// saved; v7.3.0 rc2 timed the 15 min from the first store (C6), and stalled
// every 15 min all day. Loop context, like every store, so the array cannot
// shift under the write and no record can be torn.
static void routeCacheWrite(uint32_t nowMs) {
  const size_t bytes = (size_t)s_routes.n * sizeof(RouteRec);
  bool ok = false;
  File f = FFat.open(kRouteFile, FILE_WRITE);
  if (f) {
    ok = f.write((const uint8_t*)s_routes.recs, bytes) == bytes;
    f.close();
  }
  fsFlashNote(nowMs);             // an open that failed may still have touched FAT
  if (ok) {
    routeMarkFlushed(s_routes, nowMs);
  } else {
    // Kept dirty and retried in AR_ROUTE_FLUSH_RETRY_MS, doubling while it
    // keeps failing -- never at loop rate, and not dropped until some
    // unrelated store re-dirtied the table (R2-C8, review L2).
    Serial.println("[route] cache flush failed - retry pending");
    routeFlushFailed(s_routes, nowMs);
  }
}

void enrichRouteCacheFlush(uint32_t nowMs) {
  if (!s_rtFsOk || !s_routes.recs) return;
  if (!routeFlushDue(s_routes, nowMs, kRouteFlush)) return;
  // Not within AR_FS_WRITE_GUARD_MS of another flash write (R2-C8): stays
  // due, and a later pass takes it once the bus has been quiet.
  if (!fsFlashQuiet(nowMs)) return;
  routeCacheWrite(nowMs);
}

// Review M2: a deliberate reboot would otherwise discard up to 4 h of routes.
// Loop context (the panel's Reboot button and the web handlers both run
// inside loop()). Ignores the quiet period, the gap and the bound, and does
// NOT wait for fsFlashQuiet(): that guard keeps two shakes apart for someone
// watching, the screen is about to go dark anyway, and waiting would freeze
// the loop for up to AR_FS_WRITE_GUARD_MS before the restart. The write is
// still noted. Never call it while an OTA image is being written.
void enrichRouteCacheFlushNow() {
  if (!s_rtFsOk || !routeFlushNowNeeded(s_routes)) return;
  Serial.println("[route] writing the cache before a restart");
  routeCacheWrite(millis());
}


// ---------- weather job/flags ----------
struct WxJob { double lat, lon; };
static WxJob         s_wxJob;                  // written in loop ctx before spawn
static volatile bool s_wxBusy   = false;       // wx task alive
static bool          s_wxForce  = true;        // loop-ctx only: fetch ASAP
static uint32_t      s_wxLastKick = 0;
// Set by wxTask when it loses the TLS gate after being spawned. Without it the
// task silently consumed its 15-minute slot, so one lost race meant no weather
// for the rest of the boot (field-observed: wx.valid stayed false all session).
static volatile bool s_wxRetrySoon = false;

// ---------- ISS job/flags ----------
static volatile bool s_issBusy    = false;     // iss task alive
static bool          s_issFirst   = true;      // loop-ctx only
static uint32_t      s_issLastKick = 0;
static int           s_issFails   = 0;         // task-ctx only (tasks serialized)

// ---------- route job (in-progress flag is g_routeFetching, state.h) ----------
struct RouteJob { char hex[8]; char flight[12]; char key[sizeof(RouteRec::cs)]; };
static RouteJob s_routeJob;                    // written in loop ctx before spawn

// ============================================================
//  Shared HTTPS GET -> JSON (task context)
// ============================================================
static volatile uint32_t s_routeRetryAfterMs = 0;   // request cooldown after defer
// Posted with g_routeRes* under g_dataMux: the cache key the result belongs to,
// and whether it is a network answer loop must store (a cache hit must not
// re-store itself). Part of the same single-slot handover (C6).
static char          s_routeResKey[sizeof(RouteRec::cs)] = "";
static bool          s_routeResStore = false;

// outCode (optional) receives the HTTP status, or 0 when the request never got
// far enough to have one (TLS gate shut / begin failed). Callers use it to tell
// "the server answered: no such callsign" (404 — cache it) from "we never got
// an answer" (timeout/-1 — retry later).
// outDeferred must be a CALLER-LOCAL bool, not a file static: wxTask and
// routeTask have independent busy flags and both run on core 0, so a shared
// flag could be cleared by one task inside the other's read window — which
// silently converted a deferral into a permanent "no route".
static bool httpsGetJson(const char* url, JsonDocument& doc,
                         JsonDocument* filter, const char* tag,
                         int* outCode = nullptr, bool* outDeferred = nullptr) {
  if (outCode) *outCode = 0;
  if (outDeferred) *outDeferred = false;
  if (!tlsTryAcquire()) {                      // one TLS connection at a time
    if (outDeferred) *outDeferred = true;
    Serial.printf("[enrich] %s: TLS busy - deferred\n", tag);
    return false;                              // all callers re-poll later
  }
  bool ok = false;
  {
    WiFiClientSecure client;
    client.setInsecure();                      // keyless public APIs, no pinning
    HTTPClient http;
    http.setTimeout(kHttpTimeoutMs);
    http.useHTTP10(true);                      // no chunked TE -> stream parse safe
    if (!http.begin(client, url)) {
      Serial.printf("[enrich] %s: begin failed\n", tag);
      tlsRelease();
      return false;
    }
    http.addHeader("User-Agent", AR_USER_AGENT);
    int code = http.GET();
    if (outCode) *outCode = code;
    if (code != HTTP_CODE_OK) {
      Serial.printf("[enrich] %s: http %d\n", tag, code);
      http.end();
      tlsRelease();
      return false;
    }
    // C8: an overall deadline and a byte cap. Before, a drip-feeding host held
    // this task, its busy flag and the single TLS slot for as long as it liked.
    DeadlineStream st(http.getStream(), AR_ENRICH_BODY_MS, kHttpTimeoutMs,
                      AR_ENRICH_BODY_MAX_BYTES);
    DeserializationError err = filter
      ? deserializeJson(doc, st, DeserializationOption::Filter(*filter))
      : deserializeJson(doc, st);
    if (st.stopReason() != BUDGET_OK)
      Serial.printf("[enrich] %s: body cut off: %s\n", tag, budgetStopName(st.stopReason()));
    http.end();
    if (err) Serial.printf("[enrich] %s: json parse: %s\n", tag, err.c_str());
    ok = !err;
  }                                            // client fully destroyed here
  tlsRelease();
  return ok;
}

// ============================================================
//  Weather — Open-Meteo (AR_WX_API), cadence AR_POLL_WEATHER_MS
// ============================================================
static void wxTask(void*) {
  char url[kUrlMax];
  snprintf(url, sizeof(url),
           "%s?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,wind_speed_10m,wind_direction_10m,weather_code",
           AR_WX_API, s_wxJob.lat, s_wxJob.lon);
  // Scoped so the document's destructor runs before vTaskDelete(NULL), which
  // never returns. See the note in issTask and CLAUDE.md rule 17.
  {
  DynamicJsonDocument doc(kWxDocBytes);
  bool deferred = false;
  if (httpsGetJson(url, doc, nullptr, "wx", nullptr, &deferred)) {
    JsonVariantConst cur = doc["current"];
    if (!cur.isNull() && cur["temperature_2m"].is<float>()) {
      float tempC   = cur["temperature_2m"]    | 0.0f;
      float windKmh = cur["wind_speed_10m"]    | 0.0f;  // Open-Meteo default km/h
      int   windDir = cur["wind_direction_10m"] | 0;
      int   wmo     = cur["weather_code"]       | 0;
      uint32_t nowMs = millis();
      portENTER_CRITICAL(&g_dataMux);
      g_wx.tempC      = tempC;
      g_wx.windKmh    = windKmh;
      g_wx.windDirDeg = windDir;
      g_wx.wmoCode    = wmo;
      g_wx.fetchedMs  = nowMs;
      g_wx.valid      = true;                  // validity flag last
      portEXIT_CRITICAL(&g_dataMux);
      Serial.printf("[enrich] wx %.1fC wind %.0fkm/h @%d wmo %d\n",
                    tempC, windKmh, windDir, wmo);
    } else {
      Serial.println("[enrich] wx: payload missing 'current' block");
    }
  } else if (deferred) {
    s_wxRetrySoon = true;   // don't swallow the 15-minute slot over a lost race
  }
  }                                            // <-- doc destructor runs HERE
  s_wxBusy = false;
  vTaskDelete(NULL);
}

void enrichKickWeather() {
  s_wxForce = true;                            // next enrichLoop pass spawns it
}

// ============================================================
//  ISS — open-notify (AR_ISS_API), cadence AR_POLL_ISS_MS
// ============================================================
static void issTask(void*) {
  uint32_t issH0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  // Plain HTTP by design (see AR_ISS_API in config.h): one less ~35 KB mbedTLS
  // handshake, and at a 15 s cadence one less competitor for the single-slot
  // TLS gate. The old "esp-tls leaks 1.5 KB per connection" rationale is
  // retracted -- see V7_PORT.md note 9 -- but the choice stands on its own.
  // open-notify returns iss_position lat/lon as STRINGS.
  //
  // THE SCOPE BELOW IS LOAD-BEARING. vTaskDelete(NULL) never returns, so C++
  // destructors for objects living in this function's scope are never run.
  // DynamicJsonDocument owns a heap buffer; left at task scope it leaked
  // kIssDocBytes on EVERY poll -- 1088 B of internal SRAM including allocator
  // overhead, every 15 s, which is 72.5 B/s and was the entire "mystery" drain.
  // Identified by heap_caps_walk(): the surviving blocks literally contained
  // "iss_position.latitude.51.4031", one per poll. See CLAUDE.md rule 17.
  bool ok = false;
  {
  DynamicJsonDocument doc(kIssDocBytes);
  bool fetched = false;
  {
    WiFiClient net;
    HTTPClient http;
    http.setConnectTimeout(3000);
    http.setTimeout(kHttpTimeoutMs);
    http.useHTTP10(true);
    if (http.begin(net, AR_ISS_API)) {
      http.addHeader("User-Agent", AR_USER_AGENT);
      int code = http.GET();
      if (code == HTTP_CODE_OK) {
        DeadlineStream st(http.getStream(), AR_ISS_BODY_MS, kHttpTimeoutMs,
                          AR_ENRICH_BODY_MAX_BYTES);
        fetched = !deserializeJson(doc, st);
      }
      else
        Serial.printf("[enrich] iss: http %d\n", code);
      http.end();
    }
  }
  if (fetched) {
    double lat = atof(doc["iss_position"]["latitude"]  | "999");
    double lon = atof(doc["iss_position"]["longitude"] | "999");
    double alt = 420.0;                        // open-notify has no altitude
    if (lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0) {
      uint32_t nowMs = millis();
      portENTER_CRITICAL(&g_dataMux);
      g_iss.lat = lat; g_iss.lon = lon; g_iss.altKm = alt;
      g_iss.fetchedMs = nowMs;
      g_iss.valid = true;
      portEXIT_CRITICAL(&g_dataMux);
      ok = true;
    } else {
      Serial.println("[enrich] iss: coords missing/out of range");
    }
  }
  if (ok) {
    s_issFails = 0;
  } else if (++s_issFails >= kIssFailLimit) {
    portENTER_CRITICAL(&g_dataMux);
    g_iss.valid = false;                       // stale ISS is worse than none
    portEXIT_CRITICAL(&g_dataMux);
    Serial.printf("[enrich] iss: %d consecutive fails - invalidated\n", s_issFails);
  }
  }                                            // <-- doc destructor runs HERE
  // Now that the document is gone, this reading is meaningful. Previously
  // g_heapDeltaIss/g_issRuns were declared, published to /metrics and NEVER
  // incremented, so "ISS contributes exactly 0" was a hardcoded zero being
  // read as a measurement -- which is why the drain was misattributed to the
  // feeder for three sessions.
  g_heapDeltaIss += (int32_t)issH0 -
                    (int32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  g_issRuns++;
  s_issBusy = false;
  vTaskDelete(NULL);
}

// ============================================================
//  Route — adsbdb (AR_ROUTE_API + callsign), single-slot result
// ============================================================
// Body extracted from the task entry point on purpose. vTaskDelete(NULL) never
// returns, so every `return` here is a path on which C++ destructors WOULD have
// been skipped had the code lived in routeTask itself -- and routeTask has four
// exits. Returning from a plain function runs ~DynamicJsonDocument on all of
// them. See CLAUDE.md rule 17.
static void routeTaskBody() {
  char org[5] = "", dst[5] = "", airline[sizeof(g_routeResAirline)] = "";
  bool final = false;                          // may we mark the callsign tried?
  // Callsign comes straight off the ADS-B wire. The job's key holds only
  // [A-Z0-9] (routeKeyFromCallsign, in loop context) so a hostile broadcast
  // can't inject path/query segments -- and it is the same key the cache uses.
  const char* safe = s_routeJob.key;
  if (!safe[0]) {                              // nothing valid to look up
    portENTER_CRITICAL(&g_dataMux);
    s_routeResKey[0] = 0;
    s_routeResStore = false;
    strlcpy(g_routeResHex, s_routeJob.hex, sizeof(g_routeResHex));
    g_routeResOrigin[0] = 0;
    g_routeResDest[0] = 0;
    g_routeResAirline[0] = 0;
    g_routeResFinal = true;                    // a blank callsign never resolves
    g_routeResReady = true;
    portEXIT_CRITICAL(&g_dataMux);
    g_routeFetching = false;
    return;
  }
  char url[kUrlMax];
  snprintf(url, sizeof(url), "%s%s", AR_ROUTE_API, safe);
  StaticJsonDocument<512> filt;                // v6-proven filter + doc sizes
  filt["response"]["flightroute"]["origin"]["iata_code"]      = true;
  filt["response"]["flightroute"]["destination"]["iata_code"] = true;
  // The same response carries the operator. Feeder aircraft databases are
  // FAA/Transport-Canada centric, so foreign registrations arrive with an
  // empty ownOp and used to show only callsign initials.
  filt["response"]["flightroute"]["airline"]["name"]          = true;
  DynamicJsonDocument doc(kRouteDocBytes);
  int  code = 0;
  bool deferred = false;
  if (httpsGetJson(url, doc, &filt, "route", &code, &deferred)) {
    JsonVariantConst fr = doc["response"]["flightroute"];
    // S9: held to the cache's alphabets at the source, so the panel, MQTT,
    // the API and /rt/tbl all see the same clean strings. An airport code
    // that is not [A-Z0-9]{3,4} is shown as unknown rather than repaired.
    routeCleanResult(fr["origin"]["iata_code"] | "", fr["destination"]["iata_code"] | "",
                     fr["airline"]["name"] | "", org, dst, airline);
    final = true;                              // the server answered
  } else if (deferred) {
    // Lost the TLS gate — NOT an answer. Don't mark tried; the main loop
    // re-requests once the cooldown passes.
    s_routeRetryAfterMs = millis() + 2500;
    g_routeFetching = false;
    return;
  } else if (code == 404) {
    final = true;    // adsbdb genuinely has no route for this callsign; cache it
  } else {
    // Timeout, DNS failure, 5xx, truncated JSON — we learned nothing. Posting
    // this as "tried" is what made routes vanish permanently after one hiccup.
    s_routeRetryAfterMs = millis() + 10000;
    g_routeFetching = false;
    return;
  }
  portENTER_CRITICAL(&g_dataMux);
  strlcpy(s_routeResKey,     safe,           sizeof(s_routeResKey));
  s_routeResStore = final;                     // loop stores it (C6)
  strlcpy(g_routeResHex,     s_routeJob.hex, sizeof(g_routeResHex));
  strlcpy(g_routeResOrigin,  org,            sizeof(g_routeResOrigin));
  strlcpy(g_routeResDest,    dst,            sizeof(g_routeResDest));
  strlcpy(g_routeResAirline, airline,        sizeof(g_routeResAirline));
  g_routeResFinal = final;
  g_routeResReady = true;                      // ready flag LAST
  portEXIT_CRITICAL(&g_dataMux);
  Serial.printf("[enrich] route %s: %s -> %s (%s)\n", s_routeJob.flight,
                org[0] ? org : "?", dst[0] ? dst : "?",
                airline[0] ? airline : "no airline");
  g_routeFetching = false;
}

// Task entry point: run the body so every exit path unwinds normally and the
// JsonDocument destructor actually runs, THEN die.
static void routeTask(void*) {
  routeTaskBody();
  vTaskDelete(NULL);
}

// Copy `in` to `out` with leading/trailing spaces removed.
static void trimCopy(char* out, size_t outLen, const char* in) {
  while (*in == ' ') in++;
  strlcpy(out, in, outLen);
  size_t n = strlen(out);
  while (n > 0 && out[n - 1] == ' ') out[--n] = '\0';
}

void enrichRequestRoute(const char* hex, const char* flight) {
  if (g_routeFetching) return;                 // dedupe: one lookup in flight
  if (g_routeResReady) return;                 // single slot: never overwrite an
                                               // answer loop has not applied yet
  if ((int32_t)(millis() - s_routeRetryAfterMs) < 0) return;   // TLS-busy cooldown
  if (!hex || !hex[0] || !flight) return;
  // Check the gate HERE, not inside the task: loop() re-requests every pass
  // while the selected aircraft has no route, and each spawn costs a 12 KB
  // internal stack. Setting the cooldown also throttles the heap query.
  // Cache first: a hit needs no task, no TLS and no heap, so routes keep
  // working with the gate shut and straight after a reboot.
  // One key for lookup and store (C6: they used to differ, so a callsign with
  // any non-alphanumeric character never hit the cache).
  char key[sizeof(RouteRec::cs)];
  routeKeyFromCallsign(flight, key);
  {
    const int i = routeFind(s_routes, key);
    if (i >= 0) {
      const RouteRec& r = s_routes.recs[i];
      portENTER_CRITICAL(&g_dataMux);
      s_routeResKey[0] = 0;
      s_routeResStore = false;                 // already cached
      strlcpy(g_routeResHex,     hex,           sizeof(g_routeResHex));
      strlcpy(g_routeResOrigin,  r.org,         sizeof(g_routeResOrigin));
      strlcpy(g_routeResDest,    r.dst,         sizeof(g_routeResDest));
      strlcpy(g_routeResAirline, r.air,         sizeof(g_routeResAirline));
      g_routeResFinal = true;
      g_routeResReady = true;
      portEXIT_CRITICAL(&g_dataMux);
      return;
    }
  }
  if (!tlsGateOpen()) { s_routeRetryAfterMs = millis() + 3000; return; }
  char fl[sizeof(s_routeJob.flight)];
  trimCopy(fl, sizeof(fl), flight);
  if (!fl[0]) return;                          // blank callsign -> nothing to ask
  strlcpy(s_routeJob.hex, hex, sizeof(s_routeJob.hex));       // loop-ctx snapshot
  strlcpy(s_routeJob.flight, fl, sizeof(s_routeJob.flight));
  strlcpy(s_routeJob.key, key, sizeof(s_routeJob.key));
  g_routeFetching = true;
  if (xTaskCreatePinnedToCore(routeTask, "route", AR_NET_TASK_STACK,
                              NULL, 1, NULL, 0) != pdPASS) {
    g_routeFetching = false;
    // Cooldown is essential here: loop() re-requests every pass, so without it
    // a failing spawn becomes a failed 12 KB malloc plus a Serial line at loop
    // rate — which blocks loop() on the UART and stalls LVGL entirely.
    s_routeRetryAfterMs = millis() + 5000;
    Serial.println("[enrich] route: task spawn failed");
  }
}

bool enrichApplyRoute() {
  if (!g_routeResReady) return false;
  char hex[8], org[5], dst[5], airline[sizeof(g_routeResAirline)];
  char key[sizeof(s_routeResKey)];
  bool final, store;
  portENTER_CRITICAL(&g_dataMux);
  strlcpy(key,     s_routeResKey,     sizeof(key));
  store = s_routeResStore;
  strlcpy(hex,     g_routeResHex,     sizeof(hex));
  strlcpy(org,     g_routeResOrigin,  sizeof(org));
  strlcpy(dst,     g_routeResDest,    sizeof(dst));
  strlcpy(airline, g_routeResAirline, sizeof(airline));
  final = g_routeResFinal;
  g_routeResReady = false;
  portEXIT_CRITICAL(&g_dataMux);
  // Store before the track lookup: the answer is about the callsign, and is
  // worth keeping even if the aircraft dropped while it was being fetched.
  // millis(), later in the pass than the flush stage's `now`: routeFlushDue
  // reads a stamp up to kFlashGateSkewMs ahead as no time elapsed (review L1),
  // so the stage order is not what keeps this right.
  if (store && final) routeStore(s_routes, key, org, dst, airline, millis());
  Track* t = tracksFindByHex(hex);
  if (!t) return false;                        // track dropped while fetching
  if (org[0]) strlcpy(t->origin, org, sizeof(t->origin));
  if (dst[0]) strlcpy(t->dest,   dst, sizeof(t->dest));
  // Fill the operator only when the feeder didn't know it — a local aircraft
  // database entry is more specific than adsbdb's airline name. mergePlane()
  // never overwrites ownOp with a blank, so this survives later polls.
  if (airline[0] && !t->ownOp[0]) strlcpy(t->ownOp, airline, sizeof(t->ownOp));
  t->routeTried = final;                       // transient failure -> retry later
  return g_selHex[0] && !strcmp(g_selHex, hex);   // true only for selected a/c
}

// ============================================================
//  Scheduler (loop context)
// ============================================================
// Walk the distance-sorted in-range list and give ONE untried aircraft a route
// lookup per interval. Nearest first, so the aircraft the user is most likely
// to care about resolve soonest. enrichRequestRoute() does the deduping, the
// cooldown and the TLS gating, so this stays a simple picker.
void enrichRouteWalk(uint32_t nowMs) {
  static uint32_t lastWalkMs = 0;
  if (!g_wifiUp || g_routeFetching || g_routeResReady) return;
  if ((int32_t)(nowMs - lastWalkMs) < (int32_t)AR_POLL_ROUTE_MS) return;
  if (!tlsGateOpen()) { lastWalkMs = nowMs; return; }   // throttle the heap query
  for (int i = 0; i < g_orderN; i++) {
    Track& t = g_tracks[g_orderIdx[i]];
    if (t.routeTried || !t.flight[0]) continue;
    // Only airline-style callsigns have routes; skip GA tails so we don't burn
    // the interval on lookups adsbdb will 404 anyway.
    char icao[4];
    if (!logosIcaoFromFlight(t.flight, icao)) continue;
    lastWalkMs = nowMs;
    enrichRequestRoute(t.hex, t.flight);
    return;                                    // one per interval
  }
  lastWalkMs = nowMs;                          // nothing to do; re-check later
}

void enrichLoop(uint32_t nowMs) {
  if (!g_wifiUp) return;

  // Weather: cadence AR_POLL_WEATHER_MS, or forced by enrichKickWeather().
  if (s_wxRetrySoon && !s_wxBusy) {            // task lost the gate: re-arm short
    s_wxRetrySoon = false;
    s_wxLastKick = nowMs - AR_POLL_WEATHER_MS + kTlsRetryMs;
  }
  if (g_set.wxEn && !s_wxBusy &&
      (s_wxForce || nowMs - s_wxLastKick >= AR_POLL_WEATHER_MS)) {
    // Gate in loop context — spawning a 12 KB-stack task only for it to find
    // the TLS gate shut wastes the internal RAM the gate exists to protect.
    // Re-arm on a short retry instead of re-testing the heap every loop pass.
    if (!tlsGateOpen()) {
      s_wxForce = false;
      s_wxLastKick = nowMs - AR_POLL_WEATHER_MS + kTlsRetryMs;
    } else {
      s_wxForce = false;
      s_wxLastKick = nowMs;
      s_wxJob.lat = g_set.homeLat;             // snapshot in loop ctx (torn-read rule)
      s_wxJob.lon = g_set.homeLon;
      s_wxBusy = true;
      if (xTaskCreatePinnedToCore(wxTask, "wx", AR_NET_TASK_STACK,
                                  NULL, 1, NULL, 0) != pdPASS) {
        s_wxBusy = false;
        Serial.println("[enrich] wx: task spawn failed");
      }
    }
  }

  // ISS: cadence AR_POLL_ISS_MS.
  if (g_set.issEn && !s_issBusy &&
      (s_issFirst || nowMs - s_issLastKick >= AR_POLL_ISS_MS)) {
    s_issFirst = false;
    s_issLastKick = nowMs;
    s_issBusy = true;
    if (xTaskCreatePinnedToCore(issTask, "iss", AR_NET_TASK_STACK,
                                NULL, 1, NULL, 0) != pdPASS) {
      s_issBusy = false;
      Serial.println("[enrich] iss: task spawn failed");
    }
  }
}
