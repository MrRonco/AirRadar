// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feeder.cpp — aircraft data acquisition (local feeder first, cloud fallback)
//
// Ported from the proven v6 fetch architecture (fetchAircraftData/fetchParse/
// feedFillFilter/fetchStats/startFetch). Runs as a short-lived task on core 0:
//   * local feeder: plain HTTP, fast connect timeout, alternate
//     /tar1090/data/ <-> /data/ path retry, seen_pos staleness skip
//   * fallback: the cloud point query, AR_CLOUD_API (logic/cloud_url)
// Results land in g_pendingPlanes/g_pendingCount/g_pendingHeard/g_pendingLocal
// under g_dataMux with g_pendingReady set last. stats.json piggybacks after a
// successful local fetch every AR_POLL_STATS_MS -> g_feedMsgRate.
//
// THREADING: feederLoop/feederKick/feederUpdateSrcName run in loop context
// (core 1). The fetch task only reads its job snapshot (never g_set) and only
// writes the g_pending* buffers + g_feedMsgRate under g_dataMux. No LVGL here.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>
#include "feeder.h"
#include "net_tasks.h"
#include "../logic/geo.h"
#include "../logic/feed_sanitize.h"
#include "../logic/feed_accept.h"
#include "../logic/text_valid.h"
#include "../logic/feed_policy.h"
#include "../logic/validate.h"
#include "../logic/tls_policy.h"
#include "../logic/cloud_url.h"
#include "../logic/cloud_gate.h"
#include "../logic/http_body.h"
#include "feed_stream.h"
#include "deadline_stream.h"
#include "http_body_client.h"
#include "deadline_client.h"

// ---------- file-local constants (no magic numbers) ----------
static const uint32_t HTTP_LAN_CONNECT_MS  = 1500;   // LAN: fail fast
static const uint32_t HTTP_LAN_TIMEOUT_MS  = 4000;
static const uint32_t HTTP_CLOUD_TIMEOUT_MS = 12000; // TLS + slow API headroom
static const size_t   FEED_URL_MAX     = 160;        // job snapshot URL buffer
static const size_t   FILTER_DOC_BYTES = 1024;       // shared parse filter
// One aircraft's filtered document. Host-measured with this filter on a fully
// populated readsb record: 864 B at 64-bit (16-byte slots on the device make
// it ~540 B). 2 KB leaves room for long database strings.
static const size_t   FEED_ELEM_DOC_BYTES = 2048;
// Bytes searched for the "aircraft"/"ac" key. Both dialects put it after a few
// short fields; an endless prefix must not be read for ever.
static const size_t   FEED_SCAN_MAX_BYTES = 8192;
// A reused socket is drained to the end of the body (the "]}" after the array)
// so the next response starts at its status line. More than this left over is
// not a trailer: drop the socket instead.
static const size_t   FEED_DRAIN_MAX_BYTES = 4096;
static const size_t   STATS_FILTER_BYTES = 192;
static const size_t   STATS_DOC_BYTES  = 4096;

static const char     PATH_TAR1090[]   = "/tar1090/data/";
static const char     PATH_PLAIN[]     = "/data/";
static const char     STATS_FILE[]     = "stats.json";

// ---------- job snapshot (captured in loop context before task spawn) ----------
// Tasks must never read g_set (String/double torn-read risk) — everything the
// fetch needs is copied here first. One task at a time (g_fetchInProgress),
// so a single static job slot is safe.
struct FeederJob {
  double   homeLat, homeLon;
  int      rangeKm;
  uint32_t kickSeq;          // feederKick()'s count: a change resets the cloud backoff
  char     feedUrl[FEED_URL_MAX];
};
static FeederJob s_job;

static bool      s_kick           = false;   // loop-context only
static uint32_t  s_kickSeq        = 0;       // loop-context only; copied into the job
static uint32_t  s_lastFetchStart = 0;       // loop-context only
static uint32_t  s_lastStatsStart = 0;       // fetch-task only (serialized)
static ApiPlane* s_parseBuf       = nullptr; // fetch-task only, lazy PSRAM

// Persistent TCP socket for the local feeder.
//
// WHY: the 2 s poll opened a fresh connection every time — ~30 per minute — and
// measured instrumentation attributed the entire ~72 B/s internal-heap drain to
// feeder run count (iss contributed exactly 0). The drain plateaued below
// AR_TLS_HEAP_FLOOR, which is what silently shut off routes, weather and logo
// fetches for the rest of every boot.
//
// The feeder speaks HTTP/1.0 deliberately: HTTP/1.0 has no chunked transfer
// encoding, so deserializeJson(doc, http.getStream()) can never be fed chunk
// headers. HTTP/1.0 also defaults to close-per-request — unless the client asks
// for persistence explicitly. Verified against the real feeder: nginx answers an
// HTTP/1.0 request carrying "Connection: keep-alive" with both
// "Connection: keep-alive" AND "Content-Length". So we get connection reuse and
// keep the no-chunking guarantee. One connection per boot instead of 30/min.
//
// Task context only, and one feeder task exists at a time (g_fetchInProgress),
// so a single static socket needs no lock.
static WiFiClient s_lan;
static char       s_lanAuth[FEED_URL_MAX] = "";   // scheme://host:port in use

// "http://h:8080/a/b.json" -> "http://h:8080". Empty on a malformed URL.
static void urlAuthority(const char* url, char* out, size_t outSz) {
  out[0] = '\0';
  const char* p = strstr(url, "://");
  if (!p) return;
  const char* slash = strchr(p + 3, '/');
  size_t n = slash ? (size_t)(slash - url) : strlen(url);
  if (n >= outSz) return;
  memcpy(out, url, n);
  out[n] = '\0';
}

// Hand back the shared socket, dropping it first if the target moved. Without
// this, editing the feeder URL would send the new path down the old server's
// still-open connection — HTTPClient::connect() reuses on connected() alone and
// never re-checks the host.
static WiFiClient& lanSocket(const char* url) {
  char auth[FEED_URL_MAX];
  urlAuthority(url, auth, sizeof(auth));
  if (strcmp(auth, s_lanAuth) != 0) {
    s_lan.stop();
    strlcpy(s_lanAuth, auth, sizeof(s_lanAuth));
  }
  return s_lan;
}

// ============================================================
//  Small helpers (task context)
// ============================================================
static void postPendingFail() {
  portENTER_CRITICAL(&g_dataMux);
  g_pendingOk    = false;
  g_pendingReady = true;                     // ready flag last
  portEXIT_CRITICAL(&g_dataMux);
}

static ApiPlane* parseBuf() {
  if (!s_parseBuf) {
    const size_t bytes = sizeof(ApiPlane) * AR_MAX_TRACKS;
    s_parseBuf = (ApiPlane*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!s_parseBuf)                          // PSRAM missing? last-ditch internal
      s_parseBuf = (ApiPlane*)heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
    if (!s_parseBuf) Serial.println("[feeder] parse buffer alloc failed");
  }
  return s_parseBuf;
}

// Derive the alternate local path: /tar1090/data/ <-> /data/.
// Returns false if the URL has neither marker or the result would not fit.
static bool buildAltUrl(const char* url, char* out, size_t outSz) {
  const char* from = PATH_TAR1090;
  const char* to   = PATH_PLAIN;
  const char* hit  = strstr(url, from);
  if (!hit) { from = PATH_PLAIN; to = PATH_TAR1090; hit = strstr(url, from); }
  if (!hit) return false;
  size_t head = (size_t)(hit - url);
  const char* tail = hit + strlen(from);
  if (head + strlen(to) + strlen(tail) + 1 > outSz) return false;
  memcpy(out, url, head);
  out[head] = '\0';
  strlcat(out, to, outSz);
  strlcat(out, tail, outSz);
  return true;
}

// ============================================================
//  Parsing (shared by local + cloud) — v6 fetchParse semantics
// ============================================================
static void parsePlane(JsonObject ac, ApiPlane& p) {
  memset(&p, 0, sizeof(ApiPlane));
  strlcpy(p.hex,      ac["hex"]      | "", sizeof(p.hex));
  strlcpy(p.flight,   ac["flight"]   | "", sizeof(p.flight));
  strlcpy(p.typeCode, ac["t"]        | "", sizeof(p.typeCode));
  strlcpy(p.category, ac["category"] | "", sizeof(p.category));
  strlcpy(p.squawk,   ac["squawk"]   | "", sizeof(p.squawk));
  strlcpy(p.reg,      ac["r"]        | "", sizeof(p.reg));
  strlcpy(p.desc,     ac["desc"]     | "", sizeof(p.desc));
  strlcpy(p.ownOp,    ac["ownOp"]    | "", sizeof(p.ownOp));
  if (ac["year"].is<const char*>())
    strlcpy(p.year, ac["year"] | "", sizeof(p.year));
  else if (ac["year"].is<int>())
    snprintf(p.year, sizeof(p.year), "%d", ac["year"].as<int>());
  int flags = ac["dbFlags"] | 0;
  p.mil = ((flags & 3) != 0);
  p.lat = ac["lat"];
  p.lon = ac["lon"];
  p.gsKt     = ac["gs"]    | 0.0f;
  p.trackDeg = ac["track"] | 0.0f;
  if      (ac["alt_baro"].is<int>())         p.altFt = ac["alt_baro"];
  else if (ac["alt_baro"].is<const char*>()) p.altFt = 0;      // "ground"
  else if (ac["alt_geom"].is<int>())         p.altFt = ac["alt_geom"];
  else                                       p.altFt = -1;
  if      (ac["baro_rate"].is<int>()) p.vRateFpm = ac["baro_rate"];
  else if (ac["geom_rate"].is<int>()) p.vRateFpm = ac["geom_rate"];
  else                                p.vRateFpm = 0;
  p.navAltFt = ac["nav_altitude_mcp"].is<int>() ? ac["nav_altitude_mcp"].as<int>() : -1;
}

// PSRAM for the per-aircraft document: allocations under 4 KB would otherwise
// land in internal RAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), the heap the
// TLS gate rations.
struct PsramJsonAllocator {
  void* allocate(size_t n) {
    void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_8BIT);
  }
  void deallocate(void* p) { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) { return heap_caps_realloc(p, n, MALLOC_CAP_8BIT); }
};
typedef BasicJsonDocument<PsramJsonAllocator> ElemJsonDocument;

static volatile uint32_t s_parseFails = 0;           // feederParseFailures()
static volatile uint8_t  s_lastParseErr = FPE_OK;    // feederLastParseError()

// C7: stream the array one aircraft at a time. v7.2.6 deserialised the whole
// feed into one 64 KB document, which a busy sky overflowed (~310 typical
// records, ~120 fully-populated ones -- measured on the host with this
// filter), and the overflow then fell back to the cloud. Each element now
// gets its own FEED_ELEM_DOC_BYTES document, so the feed may be any length;
// what is kept is still only the nearest AR_MAX_TRACKS in range.
static FeedParseErr fetchParse(StreamByteReader& in, bool local, const FeederJob& job) {
  StaticJsonDocument<FILTER_DOC_BYTES> filter;
  feedFillFilter(filter.to<JsonObject>());  // one element, either dialect
  ElemJsonDocument elem(FEED_ELEM_DOC_BYTES);
  // Our allocations, not the body: named as such (R2-C4), so a fragmented
  // heap is not reported as a feeder sending oversized aircraft.
  if (elem.capacity() == 0) return FPE_NO_MEMORY;
  ApiPlane* tmp = parseBuf();
  if (!tmp) return FPE_NO_MEMORY;

  // The table holds AR_MAX_TRACKS. It used to keep the FIRST that many in
  // range, in the feeder's JSON order -- and readsb/tar1090 do not sort by
  // distance. So above the cap the panel silently dropped arbitrary aircraft,
  // and NEAREST could name the wrong one because the genuinely closest target
  // happened to appear 41st. Keep the nearest instead: fill, then replace the
  // current farthest whenever a closer one arrives.
  //
  // Raising AR_MAX_TRACKS is not the fix -- g_tracks, g_pendingPlanes and
  // tracks.cpp's drain buffer are all internal .bss, which is the RAM the TLS
  // gate exists to ration (rule 11).
  FeedTally tally = {0, 0};
  NearestSet near;                          // logic/feed_sanitize: NaN-proof
  nearestInit(near, AR_MAX_TRACKS);
  const FeedParseResult res = feedParseArray(in, elem, filter, FEED_SCAN_MAX_BYTES,
                                             [&](JsonObject ac) {
    // Only lifts fields out of the JSON: every decision about them is
    // logic/feed_accept, host-tested (R3-C5). is<float>() is true for 1e999
    // and 500 alike; feedAcceptPlane is what refuses those.
    FeedCandidate c;
    c.hasLatLon = ac["lat"].is<float>() && ac["lon"].is<float>();
    c.lat = c.hasLatLon ? (double)ac["lat"] : 0.0;
    c.lon = c.hasLatLon ? (double)ac["lon"] : 0.0;
    c.seenPosS = ac["seen_pos"] | 999.0f;
    c.hex = ac["hex"] | "";
    const int slot = feedAcceptPlane(c, local, job.homeLat, job.homeLon,
                                     (float)job.rangeKm, near, tally);
    if (slot < 0) return;
    ApiPlane p;
    parsePlane(ac, p);
    // Numbers bounded (the UI casts them to int) and strings held to their
    // alphabets (S9) once, here, before anything downstream sees them.
    tmp[slot] = feedCleanStrings(feedClampNumbers(p));
  });
  if (res.err != FPE_OK) {
    Serial.printf("[feeder] JSON(%s): %s after %d aircraft\n", local ? "local" : "cloud",
                  feedParseErrName(res.err), res.elements);
    return res.err;
  }
  const int n = near.n;

  portENTER_CRITICAL(&g_dataMux);
  g_pendingCount   = n;
  g_pendingHeard   = tally.heard;
  g_pendingInRange = tally.inRange;
  memcpy(g_pendingPlanes, tmp, sizeof(ApiPlane) * n);
  g_pendingOk    = true;
  g_pendingLocal = local;
  g_pendingReady = true;                    // ready flag last
  portEXIT_CRITICAL(&g_dataMux);
  if (tally.inRange > n)
    Serial.printf("[feeder] fetch(%s): %d shown of %d in range (CAPPED), %d heard\n",
                  local ? "local" : "cloud", n, tally.inRange, tally.heard);
  else
    Serial.printf("[feeder] fetch(%s): %d in range, %d heard\n",
                  local ? "local" : "cloud", n, tally.heard);
  return FPE_OK;
}

// ============================================================
//  Sources (task context)
// ============================================================
static void noteParseFail(FeedParseErr e) {
  s_lastParseErr = (uint8_t)e;
  s_parseFails = s_parseFails + 1;          // one writer (the feeder task)
}

// After a successful local parse, consume the rest of the body so the reused
// keep-alive socket is positioned at the next response. Anything unexpected
// (no Content-Length, a large remainder, a short read) drops the socket.
static void drainLocal(Stream& st, int clen, size_t consumed) {
  if (clen < 0 || (size_t)clen < consumed ||
      (size_t)clen - consumed > FEED_DRAIN_MAX_BYTES) {
    s_lan.stop();
    return;
  }
  char sink[64];
  size_t left = (size_t)clen - consumed;
  while (left) {
    const size_t want = left < sizeof(sink) ? left : sizeof(sink);
    const size_t got = st.readBytes(sink, want);
    if (got == 0) { s_lan.stop(); return; }
    left -= got;
  }
}

// One local URL. The outcome decides what happens next (logic/feed_policy):
// only a feeder that could not be reached, or refused, sends us to the cloud.
// perr: why a 200's body was unusable (FPE_OK otherwise).
static FeedOutcome tryLocalUrl(const FeederJob& job, const char* url, FeedParseErr& perr) {
  perr = FPE_OK;
  WiFiClient& net = lanSocket(url);
  HTTPClient http;
  http.setConnectTimeout(HTTP_LAN_CONNECT_MS);
  http.setTimeout(HTTP_LAN_TIMEOUT_MS);
  http.useHTTP10(true);        // no chunked encoding, ever
  http.setReuse(true);         // ...but keep the socket (useHTTP10 clears this)
  // R2-S5: the URL may carry user:pass for an auth-fronted feeder; the log
  // never does.
  char shown[AR_URL_MAX + 1];
  httpUrlRedact(url, shown, sizeof(shown));
  if (!http.begin(net, url)) {
    Serial.printf("[feeder] bad local url %s\n", shown);
    return FEED_UNREACHABLE;
  }
  http.addHeader("Connection", "keep-alive");   // HTTP/1.0 needs this spelled out
  const int code = http.GET();
  if (code == 200) {
    // C8: the body ends at a deadline, not when the server decides to stop.
    DeadlineStream st(http.getStream(), AR_FEED_LOCAL_BODY_MS, HTTP_LAN_TIMEOUT_MS,
                      AR_FEED_BODY_MAX_BYTES);
    StreamByteReader in(st);
    perr = fetchParse(in, true, job);
    if (perr == FPE_OK) drainLocal(st, http.getSize(), in.consumed());
    else s_lan.stop();                          // mid-body: the socket is unusable
    if (st.stopReason() != BUDGET_OK)
      Serial.printf("[feeder] local body cut off: %s\n", budgetStopName(st.stopReason()));
  }
  http.end();                                   // reuse=true -> socket stays open
  const FeedOutcome o = feedOutcomeFromCode(code, perr);
  if (o == FEED_BAD_BODY || o == FEED_NOT_A_FEED) noteParseFail(perr);
  if (o != FEED_OK) Serial.printf("[feeder] local %s -> HTTP %d\n", shown, code);
  return o;
}

// FEED_OK, or why not, for the local pass as a whole. FEED_BAD_BODY and
// FEED_NOT_A_FEED mean the feeder answered and the cloud must not be asked
// (C7: it would send the home position to a third party). perr: the body
// fault behind that answer, for the panel.
static FeedOutcome tryLocal(const FeederJob& job, FeedParseErr& perr) {
  char alt[FEED_URL_MAX];
  const bool haveAlt = buildAltUrl(job.feedUrl, alt, sizeof(alt));
  const FeedOutcome o = tryLocalUrl(job, job.feedUrl, perr);
  if (feedAfterLocal(o, haveAlt, false) != FEEDN_TRY_ALT) return o;
  FeedParseErr altErr = FPE_OK;
  const FeedOutcome a = tryLocalUrl(job, alt, altErr);
  const FeedOutcome both = feedCombineAlt(o, a);   // R2-C4: a 200 stays local
  if (both == a) perr = altErr;
  return both;
}

// The feed is the one essential TLS user. If the slot is busy -- in practice
// the map task, which holds it for a whole mosaic -- wait for it, with "yield
// wanted" raised so the holder lets go at its next tile boundary and no
// optional fetch takes it first (C8). Task context: this sleeps.
static bool tlsAcquireEssentialWait(uint32_t maxMs) {
  const uint32_t t0 = millis();
  bool got = false;
  for (;;) {
    got = tlsTryAcquire(true);
    if (got || (uint32_t)(millis() - t0) >= maxMs) break;
    tlsSetYieldWanted(true);
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  tlsSetYieldWanted(false);                 // on every exit, got or not
  return got;
}

// Cloud polls skipped in a row because the slot was held (R2-C5). Feeder
// task only, and only one feeder task exists at a time.
static uint8_t s_cloudDeferred = 0;

// When the cloud may be tried again, and what each pass does next
// (logic/cloud_gate). Feeder task only, like s_cloudDeferred; /metrics
// reads its two counters from loop context (feederCloudFailures()).
static CloudGate s_cloudGate = cloudGateMake();

// The response headers that decide how the body is framed (logic/http_body).
// HTTPClient keeps only the headers named here, the last value of each
// (HTTPClient.cpp:1022, :1251).
static const char* kCloudBodyHeaders[] = {"Transfer-Encoding", "Content-Encoding",
                                          "Content-Length"};

// R2-C5: a held slot is, in practice, the map mid-mosaic, and making it
// yield costs it a torn-down session and a new handshake. Skip one poll
// first (tracks stay fresh, see AR_TLS_FEED_DEFER_POLLS); only the next one
// preempts. false: no attempt, so the backoff is not moved.
static bool cloudTlsAcquire() {
  if (!tlsTryAcquire(true)) {
    if (!tlsFeedShouldPreempt(s_cloudDeferred)) {
      s_cloudDeferred++;
      Serial.println("[feeder] TLS held - cloud pass deferred one poll");
      return false;
    }
    if (!tlsAcquireEssentialWait(AR_TLS_ESSENTIAL_WAIT_MS)) {   // essential: floor-exempt
      Serial.println("[feeder] TLS busy - cloud pass skipped");
      return false;                         // the next poll retries
    }
  }
  s_cloudDeferred = 0;
  return true;
}

// Rule 41: adsb.lol answers HTTP/1.0 with 426, so this is HTTP/1.1, and an
// HTTP/1.1 body may be chunked. HTTPClient's own defaults are HTTP/1.1 with
// keep-alive; this is one request per TLS session, so ask for close
// (setReuse(false) is what writes "Connection: close", HTTPClient.cpp:1152
// -- addHeader() refuses Connection, User-Agent and Accept-Encoding, :994,
// which is why the old addHeader("User-Agent") never reached the wire). No
// content coding: we cannot inflate. begin() only parses the URL.
static bool cloudBegin(HTTPClient& http, NetworkClient& client, const char* url) {
  http.useHTTP10(false);
  http.setReuse(false);
  http.setAcceptEncoding("identity");
  http.setUserAgent(AR_USER_AGENT);
  http.setTimeout(HTTP_CLOUD_TIMEOUT_MS);
  http.collectHeaders(kCloudBodyHeaders,
                      sizeof(kCloudBodyHeaders) / sizeof(kCloudBodyHeaders[0]));
  return http.begin(client, url);
}

// A 200's body: framed by its headers, de-chunked, parsed. CF_NONE when the
// feed was applied, otherwise why not (logic/cloud_gate). A cloud body that
// fails is counted by the gate, not by airradar_feed_parse_failures, which
// stays the LOCAL feeder's (HIL 15 reads it as "a bad local feed").
static CloudFail cloudReadBody(HTTPClient& http, const FeederJob& job) {
  // With their lengths: a String keeps an embedded NUL that c_str() would
  // silently cut at ("42\0x" read as 42) -- refused (code re-check 3).
  const String te = http.header("Transfer-Encoding");
  const String ce = http.header("Content-Encoding");
  const String cl = http.header("Content-Length");
  const HttpFramingPlan plan = httpFramingPlanN(te.c_str(), te.length(), ce.c_str(), ce.length(),
                                                cl.c_str(), cl.length(), AR_FEED_BODY_MAX_BYTES);
  if (plan.mode == HF_REFUSE) {
    // Read nothing: a body we cannot frame is not parsed as if we could.
    Serial.printf("[feeder] cloud body refused: %s\n", httpFramingWhyName(plan.why));
    return cloudFailClass(200, true, false, false, FPE_OK);
  }
  // getStream() is the raw socket (HTTPClient.cpp:836); the body client
  // de-chunks it, so the deadlines and the byte cap count decoded bytes.
  HttpBodyClient body(http.getStream(), plan, AR_FEED_BODY_MAX_BYTES);
  DeadlineStream st(body, AR_FEED_CLOUD_BODY_MS, HTTP_CLOUD_TIMEOUT_MS, AR_FEED_BODY_MAX_BYTES);
  StreamByteReader in(st);
  const FeedParseErr perr = fetchParse(in, false, job);
  const bool cut = st.stopReason() != BUDGET_OK;
  if (perr != FPE_OK) Serial.printf("[feeder] cloud body: %s\n", feedParseErrName(perr));
  if (body.failed()) Serial.printf("[feeder] cloud body framing: %s\n", body.why());
  if (cut) Serial.printf("[feeder] cloud body cut off: %s\n", budgetStopName(st.stopReason()));
  return cloudFailClass(200, false, body.failed(), cut, perr);
}

// One cloud attempt. why: the failure class when CLOUD_FAILED.
static CloudResult tryCloud(const FeederJob& job, CloudFail& why) {
  why = CF_NONE;
  DeadlineClient<WiFiClientSecure> client;
  client.setInsecure();                     // keyless public API, no cert store
  client.setHandshakeTimeout(AR_CLOUD_HANDSHAKE_S);   // the core's default is 120 s
  HTTPClient http;
  char url[kCloudUrlBytes];
  // Security L1/L7: a query that cannot be formed (off the globe, too long)
  // or parsed uses no network and is not an attempt. Found BEFORE the TLS
  // slot, so it never takes it or makes the map yield; logged once per change.
  const bool formed = cloudPointUrl(url, sizeof(url), AR_CLOUD_API, job.homeLat, job.homeLon,
                                    (float)job.rangeKm, AR_CLOUD_RADIUS_NM_CAP) &&
                      cloudBegin(http, client, url);
  if (cloudGateNoteUrl(s_cloudGate, formed, job.kickSeq))
    Serial.println("[feeder] cloud url refused - not attempted");
  if (!formed || !cloudTlsAcquire()) return CLOUD_NOT_TRIED;
  // Security M2: the request and its headers inside one deadline, from the
  // moment connect() succeeds (code re-check 1: DNS, TCP and TLS have their
  // own bounds and do not eat this one).
  client.armDeadlineOnConnect(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  const int code = http.GET();     // an unknown Transfer-Encoding is already < 0 here
  if (client.deadlinePassed()) Serial.println("[feeder] cloud headers cut off at the deadline");
  client.disarmDeadline();         // the body has its own budget (DeadlineStream)
  why = code == 200 ? cloudReadBody(http, job) : cloudFailClass(code, false, false, false, FPE_OK);
  http.end();
  tlsRelease();
  if (why == CF_NONE) return CLOUD_OK;
  Serial.printf("[feeder] cloud failed: %s (HTTP %d)\n", cloudFailName(why), code);
  return CLOUD_FAILED;
}

// ---- Feed rate: tar1090/readsb stats.json (local feeder only) ----
static void fetchStats(const FeederJob& job) {
  const char* slash = strrchr(job.feedUrl, '/');
  if (!slash) return;
  char url[FEED_URL_MAX + sizeof(STATS_FILE)];
  size_t dirLen = (size_t)(slash - job.feedUrl) + 1;
  if (dirLen + strlen(STATS_FILE) + 1 > sizeof(url)) return;
  memcpy(url, job.feedUrl, dirLen);
  url[dirLen] = '\0';
  strlcat(url, STATS_FILE, sizeof(url));

  WiFiClient& net = lanSocket(url);
  HTTPClient http;
  http.setConnectTimeout(HTTP_LAN_CONNECT_MS);
  http.setTimeout(HTTP_LAN_TIMEOUT_MS);
  http.useHTTP10(true);
  http.setReuse(true);
  if (!http.begin(net, url)) return;
  http.addHeader("Connection", "keep-alive");
  int code = http.GET();
  if (code == 200) {
    StaticJsonDocument<STATS_FILTER_BYTES> filt;
    filt["last1min"]["messages"] = true;
    DynamicJsonDocument doc(STATS_DOC_BYTES);
    DeadlineStream st(http.getStream(), AR_FEED_LOCAL_BODY_MS, HTTP_LAN_TIMEOUT_MS,
                      AR_ENRICH_BODY_MAX_BYTES);
    DeserializationError err =
        deserializeJson(doc, st, DeserializationOption::Filter(filt));
    // The whole-document parse reads to the root's '}'; drain any trailer (or
    // drop the socket if the deadline cut the body short) so the next request
    // on this keep-alive socket starts clean.
    if (err || st.stopReason() != BUDGET_OK) s_lan.stop();
    else drainLocal(st, http.getSize(), st.consumed());
    if (!err) {
      long m = doc["last1min"]["messages"] | (long)-1;
      if (m >= 0) {
        float rate = (float)m / 60.0f;
        portENTER_CRITICAL(&g_dataMux);
        g_feedMsgRate = rate;
        portEXIT_CRITICAL(&g_dataMux);
      }
    } else {
      Serial.printf("[feeder] stats JSON: %s\n", err.c_str());
    }
  } else {
    Serial.printf("[feeder] stats -> HTTP %d\n", code);
  }
  http.end();
}

// ============================================================
//  Task body
// ============================================================
static void fetchAircraft(const FeederJob& job) {
  // Wi-Fi down, or a user action since the last pass: the cloud backoff's
  // exponent is forgotten (its spacing floor is not). logic/cloud_gate.
  if (!cloudPassBegin(s_cloudGate, WiFi.status() == WL_CONNECTED, job.kickSeq, millis())) {
    postPendingFail();
    return;
  }
  FeedParseErr perr = FPE_OK;
  const FeedOutcome local = tryLocal(job, perr);  // 1) local feeder — LAN, plain HTTP
  // R2-C4: what the Overview's status row names while the feeder answers
  // with something unusable. Cleared by any pass that was not that.
  g_feedUnusable = (local == FEED_BAD_BODY || local == FEED_NOT_A_FEED) ? (uint8_t)perr
                                                                         : (uint8_t)FPE_OK;
  // Asked on EVERY pass, so a feeder that answers resets the backoff.
  switch (cloudPassPlan(s_cloudGate, local, millis())) {
    case CPASS_LOCAL_OK:
      if (millis() - s_lastStatsStart >= AR_POLL_STATS_MS) {
        s_lastStatsStart = millis();
        fetchStats(job);                    // piggyback on the good local pass
      }
      return;
    case CPASS_TRY_CLOUD: {
      // 2) cloud fallback: the feeder is genuinely not there and the gate is
      // open. Meanwhile the local feeder is still tried on every poll, so
      // its return is seen as fast as before.
      CloudFail why = CF_NONE;
      const CloudResult r = tryCloud(job, why);
      cloudGateResult(s_cloudGate, r, why, millis());   // timed from the attempt's end
      if (r == CLOUD_OK) return;
      if (r == CLOUD_FAILED)
        Serial.printf("[feeder] cloud failed (%u in a row) - next attempt in %lu s\n",
                      (unsigned)cloudGateFails(s_cloudGate),
                      (unsigned long)((cloudGateWaitMs(s_cloudGate, millis()) + 999UL) / 1000UL));
      break;
    }
    case CPASS_FAIL:
      break;
  }
  postPendingFail();
}

// Rule 45: this task's stack is in PSRAM, so nothing it reaches may touch
// flash. It parks rather than deleting itself; loop() reaps it.
extern "C" void feederTaskEntry(void* param) {
  const FeederJob* job = (const FeederJob*)param;
  // Sampled inside the task so our own stack is present in both readings
  // and cancels out; what's left is what the fetch itself failed to give back.
  uint32_t h0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  fetchAircraft(*job);
  g_heapDeltaFeeder += (int32_t)h0 -
                       (int32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  g_feederRuns++;
  g_fetchInProgress = false;                // clear in-progress flag, then park
  netTaskPark(NK_FEEDER);
}

// ============================================================
//  Public API (loop context)
// ============================================================
static uint32_t s_lastSpawnHeap = 0;   // loop-ctx net-per-poll sampler

void feederLoop(uint32_t nowMs) {
  if (g_fetchInProgress || !g_wifiUp) return;
  uint32_t cadence = g_feedIsLocal ? AR_POLL_LOCAL_MS : AR_POLL_CLOUD_MS;
  if (!s_kick && (nowMs - s_lastFetchStart) < cadence) return;
  // Rule 45: the last feeder task may be parked and not yet reaped. Never
  // deferred by the cap; the cadence is kept, so this poll runs next pass.
  if (!netSpawnAllowed(NK_FEEDER, nowMs)) return;
  s_kick = false;
  s_lastFetchStart = nowMs;

  // Snapshot everything the task needs — tasks never read g_set.
  s_job.homeLat = g_set.homeLat;
  s_job.homeLon = g_set.homeLon;
  s_job.rangeKm = g_set.rangeKm;
  s_job.kickSeq = s_kickSeq;
  if (g_set.feedUrl.length() >= sizeof(s_job.feedUrl))
    Serial.println("[feeder] feed url too long - truncated");
  strlcpy(s_job.feedUrl, g_set.feedUrl.c_str(), sizeof(s_job.feedUrl));

  // NET per-poll accounting, loop context. g_heapDeltaFeeder is sampled INSIDE
  // the task and therefore cannot see anything lost during task teardown --
  // the TCB (and an internal stack, if the PSRAM one failed) are freed by
  // netReapLoop(), after that measurement has already been taken. Sampling here,
  // immediately before each spawn, brackets a COMPLETE poll cycle including
  // teardown, so the difference between consecutive spawns is the true net
  // loss per poll. If this figure is materially larger than g_heapDeltaFeeder
  // divided by run count, the leak is in the task lifecycle, not the fetch.
  {
    uint32_t hNow = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (s_lastSpawnHeap) {
      g_heapNetFeeder += (int32_t)s_lastSpawnHeap - (int32_t)hNow;
      g_heapNetSamples++;
    }
    s_lastSpawnHeap = hNow;
  }

  g_fetchInProgress = true;
  if (!netSpawn(NK_FEEDER, &s_job, nowMs)) {
    g_fetchInProgress = false;
    Serial.println("[feeder] task spawn failed");
  }
}

// Every caller is a user action in loop context: a feeder URL, range or
// location change, or a Wi-Fi join. The sequence travels in the job, so the
// task can reset the cloud backoff without reading loop state.
void feederKick() {
  s_kick = true;
  s_kickSeq++;
}

void feederUpdateSrcName() {
  // Extract host from g_set.feedUrl: after "://", up to first '/' or ':'.
  // Userinfo first stripped (R2-S5): "u:p@host" made the source name "U",
  // shown on the panel, in /api/state and over MQTT.
  char red[AR_URL_MAX + 1];
  httpUrlRedact(g_set.feedUrl.c_str(), red, sizeof(red));
  String host = red;
  int schemeEnd = host.indexOf("://");
  if (schemeEnd >= 0) host = host.substring(schemeEnd + 3);
  int hostEnd = 0;
  while (hostEnd < (int)host.length() && host[hostEnd] != '/' && host[hostEnd] != ':')
    hostEnd++;
  host = host.substring(0, hostEnd);
  host.trim();

  String lower = host;
  lower.toLowerCase();
  IPAddress ipProbe;
  bool isIpLiteral = host.length() && ipProbe.fromString(host.c_str());
  if (!host.length() || isIpLiteral || lower.endsWith(".local")) {
    strlcpy(g_localSrcName, "LOCAL", sizeof(g_localSrcName));
    return;
  }
  // Hostname: first DNS label, uppercased, truncated to fit.
  int dot = host.indexOf('.');
  String label = (dot >= 0) ? host.substring(0, dot) : host;
  label.trim();
  label.toUpperCase();
  if (!label.length()) {
    strlcpy(g_localSrcName, "LOCAL", sizeof(g_localSrcName));
    return;
  }
  strlcpy(g_localSrcName, label.c_str(), sizeof(g_localSrcName));
}

uint32_t feederParseFailures() { return s_parseFails; }
const char* feederLastParseError() { return feedParseErrName((FeedParseErr)s_lastParseErr); }
// One writer (the feeder task, in cloudGateResult); single aligned words,
// read through volatile so loop context sees the stored value.
uint32_t feederCloudFailures() {
  return *(volatile const uint32_t*)&s_cloudGate.failuresTotal;
}
const char* feederCloudLastFailure() {
  return cloudFailName((CloudFail)*(volatile const uint8_t*)&s_cloudGate.lastFail);
}
