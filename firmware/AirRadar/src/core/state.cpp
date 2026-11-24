// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// state.cpp — shared state storage, settings persistence, core math.
#include <math.h>
#include "state.h"
#include "units.h"
#include "../logic/geo.h"
#include "../logic/tls_policy.h"

// ---------- live state ----------
Track    g_tracks[AR_MAX_TRACKS];
char     g_selHex[8] = "";
int      g_orderIdx[AR_MAX_TRACKS];
int      g_orderN = 0;
int      g_heardCount = 0;
int      g_inRangeTotal = 0;
bool     g_feedIsLocal = true;
char     g_localSrcName[AR_LOCAL_SRC_NAME_MAX] = "LOCAL";
uint32_t g_lastGoodApply = 0;
float    g_feedMsgRate = -1.0f;
WeatherState g_wx = {};
IssState     g_iss = {};

Settings    g_set;
Preferences g_prefs;

// ---------- pending ----------
portMUX_TYPE g_dataMux = portMUX_INITIALIZER_UNLOCKED;
ApiPlane g_pendingPlanes[AR_MAX_TRACKS];
int      g_pendingCount = 0;
int      g_pendingHeard = 0;
int      g_pendingInRange = 0;
bool     g_pendingLocal = true;
volatile bool g_pendingReady = false;
volatile bool g_pendingOk = false;

char g_routeResHex[8] = "";
char g_routeResOrigin[5] = "", g_routeResDest[5] = "";
char g_routeResAirline[28] = "";
volatile bool g_routeResFinal = false;
volatile bool g_routeResReady = false;

volatile bool g_fetchInProgress = false;
volatile uint8_t g_feedUnusable = 0;      // FPE_OK
volatile bool g_routeFetching = false;
Screen g_screen = SCR_MAIN;
bool   g_wifiUp = false;
bool   g_timeSynced = false;

// ============================================================
//  Settings persistence
// ============================================================
void settingsLoad() {
  g_prefs.begin(AR_NVS_NS, false);
  g_set.homeLat   = g_prefs.getDouble("lat", AR_DEFAULT_LAT);
  g_set.homeLon   = g_prefs.getDouble("lon", AR_DEFAULT_LON);
  g_set.rangeKm   = g_prefs.getInt("rng", AR_RANGE_DEFAULT);
  g_set.showLabels= g_prefs.getBool("lbl", true);
  g_set.wifiSsid  = g_prefs.getString("ssid", "");
  g_set.wifiPass  = g_prefs.getString("pass", "");
  g_set.feedUrl   = g_prefs.getString("feed", AR_DEFAULT_FEED);
  g_set.tz        = g_prefs.getString(K_TZ, AR_DEFAULT_TZ);
  g_set.panelPass = g_prefs.getString(K_PPASS, "");
  g_set.netStatic = g_prefs.getBool("nstat", false);
  g_set.netIp     = g_prefs.getString("nip", "");
  g_set.netGw     = g_prefs.getString("ngw", "");
  g_set.netMask   = g_prefs.getString("nmask", "255.255.255.0");
  g_set.netDns    = g_prefs.getString("ndns", "");
  g_set.mqttEn    = g_prefs.getBool(K_MQTT_EN, false);
  g_set.mqttUri   = g_prefs.getString(K_MQTT_URI, "");
  g_set.nightEn   = g_prefs.getBool(K_NIGHT_EN, false);
  g_set.nightFromMin = g_prefs.getInt(K_NIGHT_FROM, 23 * 60);
  g_set.nightToMin   = g_prefs.getInt(K_NIGHT_TO, 6 * 60);
  g_set.wxEn      = g_prefs.getBool(K_WX_EN, true);
  // v7.2.4 replaced the Fahrenheit boolean with a whole-system units choice.
  // A user who had ticked Fahrenheit meant "imperial", so carry them over
  // rather than silently resetting them to metric on upgrade. The old key is
  // read, never written again, and disappears on its own the first time
  // settings are saved.
  if (g_prefs.isKey(K_UNITS))
    g_set.units = (uint8_t)g_prefs.getUChar(K_UNITS, AR_UNITS_METRIC);
  else
    g_set.units = g_prefs.getBool(K_TEMP_F, false) ? AR_UNITS_IMPERIAL
                                                   : AR_UNITS_METRIC;
  if (g_set.units > AR_UNITS_IMPERIAL) g_set.units = AR_UNITS_METRIC;
  g_set.clock24   = g_prefs.getBool(K_CLOCK24, false);
  g_set.issEn     = g_prefs.getBool(K_ISS_EN, true);
  // Airline logos stay ON by default. The ICAO-in-brand-colour tile is the
  // FALLBACK, not the replacement: it renders whenever no logo is available,
  // which is most of the time -- general aviation, cargo, private and any
  // carrier missing from the pack. See ui/brandcolor.cpp.
  g_set.logoEn    = g_prefs.getBool(K_LOGO_EN, true);
  g_set.mapEn     = g_prefs.getBool(K_MAP_EN, true);
  g_set.filtCls   = (uint8_t)g_prefs.getInt(K_FILT_CLS, AR_FILT_CLS_ALL);
  g_set.filtAltLo = g_prefs.getInt(K_FILT_ALT_LO, 0);
  g_set.filtAltHi = g_prefs.getInt(K_FILT_ALT_HI, 0);
  g_set.watchlist = g_prefs.getString(K_WATCH, "");
  for (int i = 0; i < AR_MAX_FAVS; i++) {
    char k[12];
    snprintf(k, sizeof(k), "%s%dlat", K_FAV_BASE, i);
    g_set.favLat[i] = g_prefs.getDouble(k, 0.0);
    snprintf(k, sizeof(k), "%s%dlon", K_FAV_BASE, i);
    g_set.favLon[i] = g_prefs.getDouble(k, 0.0);
    snprintf(k, sizeof(k), "%s%dnam", K_FAV_BASE, i);
    g_set.favName[i] = g_prefs.getString(k, "");
    g_set.favUsed[i] = g_set.favName[i].length() > 0;
  }
  // sanity clamps — never trust stored values blindly. Written as positive
  // tests: `lat < -90 || lat > 90` let a stored NaN straight through (C13).
  if (!geoLatLonValid(g_set.homeLat, 0.0))  g_set.homeLat = AR_DEFAULT_LAT;
  if (!geoLatLonValid(0.0, g_set.homeLon))  g_set.homeLon = AR_DEFAULT_LON;
  static const int steps[] = AR_RANGE_STEPS;
  bool okRange = false;
  for (int s : steps) if (g_set.rangeKm == s) okRange = true;
  if (!okRange) g_set.rangeKm = AR_RANGE_DEFAULT;
}

void settingsSaveLocation() {
  g_prefs.putDouble("lat", g_set.homeLat);
  g_prefs.putDouble("lon", g_set.homeLon);
  g_prefs.putInt("rng", g_set.rangeKm);
}
void settingsSaveDisplay() {
  g_prefs.putBool("lbl", g_set.showLabels);
  g_prefs.putBool(K_NIGHT_EN, g_set.nightEn);
  g_prefs.putInt(K_NIGHT_FROM, g_set.nightFromMin);
  g_prefs.putInt(K_NIGHT_TO, g_set.nightToMin);
  g_prefs.putBool(K_WX_EN, g_set.wxEn);
  g_prefs.putUChar(K_UNITS, g_set.units);
  g_prefs.putBool(K_CLOCK24, g_set.clock24);
  g_prefs.putBool(K_ISS_EN, g_set.issEn);
  g_prefs.putBool(K_LOGO_EN, g_set.logoEn);
  g_prefs.putBool(K_MAP_EN, g_set.mapEn);
}
void settingsSaveFilters() {
  g_prefs.putInt(K_FILT_CLS, g_set.filtCls);
  g_prefs.putInt(K_FILT_ALT_LO, g_set.filtAltLo);
  g_prefs.putInt(K_FILT_ALT_HI, g_set.filtAltHi);
  g_prefs.putString(K_WATCH, g_set.watchlist);
}
void settingsSaveNetworkExtras() {
  g_prefs.putBool(K_MQTT_EN, g_set.mqttEn);
  g_prefs.putString(K_MQTT_URI, g_set.mqttUri);
  g_prefs.putString(K_PPASS, g_set.panelPass);
  g_prefs.putString(K_TZ, g_set.tz);
}
void settingsSaveFavs() {
  for (int i = 0; i < AR_MAX_FAVS; i++) {
    char k[12];
    snprintf(k, sizeof(k), "%s%dlat", K_FAV_BASE, i);
    g_prefs.putDouble(k, g_set.favLat[i]);
    snprintf(k, sizeof(k), "%s%dlon", K_FAV_BASE, i);
    g_prefs.putDouble(k, g_set.favLon[i]);
    snprintf(k, sizeof(k), "%s%dnam", K_FAV_BASE, i);
    g_prefs.putString(k, g_set.favUsed[i] ? g_set.favName[i] : "");
  }
}

// ============================================================
//  TLS gate (see state.h)
// ============================================================
static volatile bool s_tlsBusy = false;
static volatile bool s_tlsYieldWanted = false;   // an essential caller waits
// Who holds the slot, for the heap trap (rule 44): the granted task's handle
// (one aligned word, read without the lock) and its name, copied at the grant
// so nobody has to dereference a handle whose task may already be gone.
static void* volatile s_tlsHolder = nullptr;
static char s_tlsHolderName[AR_HEAPTRAP_NAME_LEN] = "";
static uint32_t s_tlsGrantMs = 0;                // millis() at the grant (review H2.2)

// Both tests matter: total free covers the handshake's many small allocations,
// largest-block covers mbedTLS's single ~16.4 KB contiguous record buffer.
static bool tlsHeapOk() {
  return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= AR_TLS_HEAP_FLOOR &&
         heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= AR_TLS_BLOCK_FLOOR;
}

uint32_t g_tlsShedCount = 0;           // exported in /metrics: RAM-shed forensics
uint32_t g_tlsConnCount = 0;           // successful acquisitions == TLS sessions
// Per-subsystem internal-heap accounting. Each net task samples free internal
// heap on entry and exit and accumulates the signed difference, so /metrics can
// attribute a slow drain to a specific subsystem instead of leaving it to
// guesswork. Signed on purpose: only accumulating losses would let noise
// masquerade as a leak.
int32_t  g_heapDeltaFeeder = 0;
uint32_t g_wifiReconnects = 0;
int32_t  g_heapNetFeeder = 0;
uint32_t g_heapNetSamples = 0;  uint32_t g_feederRuns = 0;
int32_t  g_heapDeltaIss    = 0;  uint32_t g_issRuns    = 0;

bool tlsTryAcquire(bool essential) {
  // The heap query stays outside the critical section (it walks the heap).
  const bool heapOk = essential || tlsHeapOk();
  bool got = false;
  TlsDecision d;
  portENTER_CRITICAL(&g_dataMux);
  d = tlsDecide(s_tlsBusy, s_tlsYieldWanted, essential, heapOk);
  if (d == TLS_GRANT) {
    s_tlsBusy = true;
    s_tlsHolder = xTaskGetCurrentTaskHandle();
    strlcpy(s_tlsHolderName, pcTaskGetName(NULL), sizeof s_tlsHolderName);
    s_tlsGrantMs = millis();
    got = true;
  }
  portEXIT_CRITICAL(&g_dataMux);
  if (d == TLS_DENY_HEAP) g_tlsShedCount++;   // shed eye-candy before the feed starves
  // Pair this against heap_free over time and the per-session leak falls out as
  // simple arithmetic instead of guesswork.
  if (got) g_tlsConnCount++;
  return got;
}

// Loop context, before a spawn: the heap test with the task's own 13,168 B
// counted (RC10 review L-2), so the task finds what loop found (rule 11).
// Every verdict goes through the episode counter (round 2, R2-L2): these
// refusals happen before a task exists, so airradar_tls_shed cannot see them.
// loop() is the only caller, so the episode state needs no lock.
static HeapShutEpisodes s_heapShut = {false, 0, 0, false};

bool netSpawnHeapOk() {
  return heapShutNote(s_heapShut,
                      tlsSpawnHeapOk(heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                                     heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                                     AR_NET_TASK_INTERNAL_B),
                      millis());
}

uint32_t netSpawnHeapShutTotal() { return s_heapShut.total; }
bool netSpawnHeapShutNow() { return s_heapShut.lastShut; }

bool tlsGateOpen() {
  return !s_tlsBusy && !s_tlsYieldWanted && netSpawnHeapOk();
}

// One essential caller exists (the feeder task), so a plain flag suffices;
// its wait loop lives in feeder.cpp because it sleeps (task context).
void tlsSetYieldWanted(bool on) { s_tlsYieldWanted = on; }
bool tlsYieldRequested() { return s_tlsYieldWanted; }

void* tlsHolderTask() { return s_tlsHolder; }

bool tlsHolderName(char* out, size_t cap, uint32_t* grantMs) {
  if (!out || !cap) return false;
  portENTER_CRITICAL(&g_dataMux);
  const bool held = s_tlsHolder != nullptr;
  strlcpy(out, held ? s_tlsHolderName : "", cap);
  if (grantMs) *grantMs = held ? s_tlsGrantMs : 0;
  portEXIT_CRITICAL(&g_dataMux);
  return held;
}

void tlsRelease() {
  portENTER_CRITICAL(&g_dataMux);
  s_tlsBusy = false;
  s_tlsHolder = nullptr;
  s_tlsHolderName[0] = '\0';
  portEXIT_CRITICAL(&g_dataMux);
}

// ============================================================
//  Math
// ============================================================
static inline double d2r(double d) { return d * M_PI / 180.0; }

float haversineKm(double la1, double lo1, double la2, double lo2) {
  return geoDistanceKm(la1, lo1, la2, lo2);   // one formula (logic/geo, R3-C5)
}

float bearingTo(double la1, double lo1, double la2, double lo2) {
  double y = sin(d2r(lo2 - lo1)) * cos(d2r(la2));
  double x = cos(d2r(la1)) * sin(d2r(la2)) -
             sin(d2r(la1)) * cos(d2r(la2)) * cos(d2r(lo2 - lo1));
  double b = atan2(y, x) * 180.0 / M_PI;
  if (b < 0) b += 360;
  return (float)b;
}

bool scopeToScreen(double lat, double lon, float& sx, float& sy) {
  float dKm = haversineKm(g_set.homeLat, g_set.homeLon, lat, lon);
  // !(d <= range), not d > range: NaN must land OUTSIDE the scope (C3).
  if (!geoWithinRange(dKm, (float)g_set.rangeKm)) return false;
  float brg = bearingTo(g_set.homeLat, g_set.homeLon, lat, lon);
  float r = (dKm / (float)g_set.rangeKm) * SCOPE_R;
  float rad = d2r(brg);
  sx = SCOPE_CX + sinf(rad) * r;
  sy = SCOPE_CY - cosf(rad) * r;
  return true;
}

// ============================================================
//  Classification / filters / colors
// ============================================================
uint8_t trackClass(const Track& t) {
  if (t.mil) return FCLS_MIL;
  const char* c = t.category;
  if (c[0] == 'A') {
    if (c[1] == '1' || c[1] == '2') return FCLS_LIGHT;
    if (c[1] == '3' || c[1] == '4' || c[1] == '5' || c[1] == '6') return FCLS_AIRLINER;
    if (c[1] == '7') return FCLS_HELI;
  }
  return FCLS_OTHER;
}

bool trackPassesFilters(const Track& t) {
  if (!(trackClass(t) & g_set.filtCls)) return false;
  if (g_set.filtAltLo > 0 && t.altFt >= 0 && t.altFt < g_set.filtAltLo) return false;
  if (g_set.filtAltHi > 0 && t.altFt >= 0 && t.altFt > g_set.filtAltHi) return false;
  return true;
}

bool trackOnWatchlist(const Track& t) {
  if (!g_set.watchlist.length()) return false;
  // comma-separated prefixes matched against reg and callsign (case-insensitive)
  String wl = g_set.watchlist;
  wl.toUpperCase();
  String reg(t.reg), fl(t.flight);
  reg.toUpperCase(); reg.trim();
  fl.toUpperCase();  fl.trim();
  int start = 0;
  while (start < (int)wl.length()) {
    int comma = wl.indexOf(',', start);
    if (comma < 0) comma = wl.length();
    String p = wl.substring(start, comma);
    p.trim();
    if (p.length()) {
      if (reg.length() && reg.startsWith(p)) return true;
      if (fl.length() && fl.startsWith(p)) return true;
    }
    start = comma + 1;
  }
  return false;
}

void altColorRGB(int altFt, uint8_t& r, uint8_t& g, uint8_t& b) {
  // Ramp lives in config.h (AR_ALT_*_RGB) because BOTH this file and theme.h
  // need it. It used to be written out twice, and when cyan left the ramp only
  // theme.h was updated -- so every glyph on the scope kept painting the old
  // teal while the legend swatch showed the new colour.
  //
  // Unknown altitude used to return 0xff6472 — byte-identical to C_RED, so an
  // aircraft with no altitude was indistinguishable from a 7700 squawk. It is
  // now plain secondary ivory; emergency owns red alone.
  uint32_t c = (altFt >= 30000)      ? AR_ALT_HIGH_RGB
             : (altFt >= 10000)      ? AR_ALT_MID_RGB
             : (altFt >= 0)          ? AR_ALT_LOW_RGB
                                     : AR_ALT_NONE_RGB;
  r = (uint8_t)(c >> 16); g = (uint8_t)(c >> 8); b = (uint8_t)c;
}
