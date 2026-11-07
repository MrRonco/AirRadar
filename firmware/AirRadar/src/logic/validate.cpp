// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// validate.cpp — see validate.h. Every check walks the WHOLE string: the
// rule-30 incident was a guard that looked at the first character and let a
// conversion function decide the rest.
#include "validate.h"
#include "geo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Trimmed view of s: [*b, *e). ASCII space and tab only, matching String::trim
// closely enough for form input.
static void trimView(const char* s, const char** b, const char** e) {
  const char* p = s;
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
  const char* q = p + strlen(p);
  while (q > p && (q[-1] == ' ' || q[-1] == '\t' || q[-1] == '\r' || q[-1] == '\n')) q--;
  *b = p;
  *e = q;
}

bool parseStrictDouble(const char* s, double* out) {
  if (!s) return false;
  const char *b, *e;
  trimView(s, &b, &e);
  const char* p = b;
  if (p < e && (*p == '-' || *p == '+')) p++;
  int digits = 0, dots = 0;
  for (; p < e; p++) {
    if (*p >= '0' && *p <= '9') { digits++; continue; }
    if (*p == '.' && dots == 0) { dots++; continue; }
    return false;                       // anything else at all
  }
  if (!digits) return false;
  // The span is now known to be [sign]digits[.digits], so strtod consumes all
  // of it; copying bounds the parse to the validated span.
  char buf[48];
  const size_t n = (size_t)(e - b);
  if (n >= sizeof(buf)) return false;   // no coordinate needs 47 characters
  memcpy(buf, b, n);
  buf[n] = 0;
  *out = strtod(buf, nullptr);
  return true;
}

bool parseLat(const char* s, double* out) {
  double v;
  if (!parseStrictDouble(s, &v) || !(v >= -90.0 && v <= 90.0)) return false;
  *out = v;
  return true;
}

bool parseLon(const char* s, double* out) {
  double v;
  if (!parseStrictDouble(s, &v) || !(v >= -180.0 && v <= 180.0)) return false;
  *out = v;
  return true;
}

// "No location" IS the shipped default (review C-L3). If the default ever
// moved to a real place, every erased panel would read as configured and
// skip the location step; this fails the build instead.
static_assert(AR_DEFAULT_LAT == 0.0 && AR_DEFAULT_LON == 0.0,
              "homeLocationSet: 'no location' is the shipped default, 0,0");

bool homeLocationSet(double lat, double lon) {
  return geoLatLonValid(lat, lon) && !(lat == AR_DEFAULT_LAT && lon == AR_DEFAULT_LON);
}

bool homeMoveAllowed(double curLat, double curLon, double newLat, double newLon) {
  return homeLocationSet(newLat, newLon) || (newLat == curLat && newLon == curLon);
}

bool parseStrictInt(const char* s, long* out) {
  if (!s) return false;
  const char *b, *e;
  trimView(s, &b, &e);
  const char* p = b;
  bool neg = false;
  if (p < e && (*p == '-' || *p == '+')) neg = (*p++ == '-');
  if (p == e) return false;
  long long v = 0;
  for (; p < e; p++) {
    if (*p < '0' || *p > '9') return false;
    v = v * 10 + (*p - '0');
    if (v > 2147483647LL) return false; // int32 is the widest field we store
  }
  *out = (long)(neg ? -v : v);
  return true;
}

int parseStrictBool(const char* s) {
  if (!s) return -1;
  if (!strcmp(s, "1") || !strcmp(s, "true") || !strcmp(s, "on")) return 1;
  if (!strcmp(s, "0") || !strcmp(s, "false") || !strcmp(s, "off")) return 0;
  return -1;
}

static bool printableNoSpace(const char* s) {
  for (const unsigned char* p = (const unsigned char*)s; *p; p++)
    if (*p <= 0x20 || *p >= 0x7F) return false;
  return true;
}

bool httpUrlValid(const char* s) {
  if (!s) return false;
  const size_t n = strlen(s);
  if (n > AR_URL_MAX) return false;
  size_t scheme = 0;
  if (!strncmp(s, "http://", 7)) scheme = 7;
  else if (!strncmp(s, "https://", 8)) scheme = 8;
  else return false;
  return n > scheme && printableNoSpace(s);
}

bool wifiSsidValid(const char* s) {
  if (!s) return false;
  const size_t n = strlen(s);
  return n >= 1 && n <= AR_SSID_MAX;
}

bool wifiPassValid(const char* s) {
  return s && strlen(s) <= AR_WIFI_PASS_MAX;
}

bool panelPassValid(const char* s) {
  if (!s) return false;
  const size_t n = strlen(s);
  if (n < AR_PPASS_MIN || n > AR_PPASS_MAX) return false;
  for (const unsigned char* p = (const unsigned char*)s; *p; p++)
    if (*p < 0x20 || *p > 0x7E) return false;   // printable ASCII, space allowed
  return true;
}

void mqttUriRedact(const char* uri, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!uri) return;
  const char* sep = strstr(uri, "://");
  const char* at = strrchr(uri, '@');   // last '@': a password may contain one
  size_t o = 0;
  auto put = [&](const char* b, const char* e) {
    for (const char* p = b; p < e && o + 1 < cap; p++) out[o++] = *p;
  };
  if (!sep || !at || at < sep + 3) {
    put(uri, uri + strlen(uri));
  } else {
    put(uri, sep + 3);
    put(at + 1, at + 1 + strlen(at + 1));
  }
  out[o] = 0;
}

MqttUriAction mqttUriDecide(const char* stored, const char* submitted) {
  if (!submitted) return MQTT_URI_KEEP;
  const char *b, *e;
  trimView(submitted, &b, &e);
  const size_t n = (size_t)(e - b);
  if (n == 0) return MQTT_URI_KEEP;
  if (n == 1 && *b == '-') return MQTT_URI_CLEAR;
  if (n > AR_URL_MAX || n <= 7 || strncmp(b, "mqtt://", 7)) return MQTT_URI_INVALID;
  for (const char* p = b; p < e; p++)
    if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7F) return MQTT_URI_INVALID;
  if (stored && *stored) {
    char red[AR_URL_MAX + 1];
    mqttUriRedact(stored, red, sizeof(red));
    if (strlen(red) == n && !strncmp(red, b, n)) return MQTT_URI_KEEP;
  }
  return MQTT_URI_SET;
}

bool parseIpv4(const char* s, uint32_t* out) {
  if (!s) return false;
  const char *b, *e;
  trimView(s, &b, &e);
  uint32_t v = 0;
  int parts = 0;
  const char* p = b;
  while (parts < 4) {
    if (p >= e || *p < '0' || *p > '9') return false;
    if (*p == '0' && p + 1 < e && p[1] >= '0' && p[1] <= '9') return false;  // "01"
    unsigned oct = 0;
    int nd = 0;
    while (p < e && *p >= '0' && *p <= '9' && nd < 4) { oct = oct * 10 + (unsigned)(*p - '0'); p++; nd++; }
    if (oct > 255 || nd > 3) return false;
    v = (v << 8) | oct;
    parts++;
    if (parts < 4) {
      if (p >= e || *p != '.') return false;
      p++;
    }
  }
  if (p != e) return false;
  *out = v;
  return true;
}

bool netmaskValid(uint32_t mask) {
  if (mask == 0) return false;
  const uint32_t inv = ~mask;
  if ((inv & (inv + 1)) != 0) return false;   // ones must be contiguous from the top
  return inv >= 3;                            // prefix <= 30
}

static bool hostAddrUsable(uint32_t a) {
  const uint32_t top = a >> 24;
  return a != 0 && a != 0xFFFFFFFFu && top != 127 && top < 224;
}

StaticIpResult staticIpCheck(uint32_t ip, uint32_t gw, uint32_t mask,
                             uint32_t dns, bool hasDns) {
  if (!netmaskValid(mask)) return STATIC_IP_BAD_MASK;
  if (!hostAddrUsable(ip)) return STATIC_IP_BAD_ADDR;
  const uint32_t host = ip & ~mask;
  if (host == 0 || host == ~mask) return STATIC_IP_BAD_ADDR;   // network / broadcast
  if (!hostAddrUsable(gw) || gw == ip || (gw & mask) != (ip & mask)) return STATIC_IP_BAD_GW;
  const uint32_t gh = gw & ~mask;
  if (gh == 0 || gh == ~mask) return STATIC_IP_BAD_GW;
  if (hasDns && !hostAddrUsable(dns)) return STATIC_IP_BAD_DNS;
  return STATIC_IP_OK;
}

PanelPassAction panelPassDecideWeb(const char* s) {
  if (!s || !*s) return PPASS_KEEP;
  if (!strcmp(s, "-")) return PPASS_CLEAR;
  return panelPassValid(s) ? PPASS_SET : PPASS_INVALID;
}

PanelPassAction panelPassDecidePanel(const char* s) {
  if (!s || !*s) return PPASS_CLEAR;
  return panelPassValid(s) ? PPASS_SET : PPASS_INVALID;
}

StaticIpResult staticIpFormCheck(const char* ip, const char* gw, const char* mask,
                                 const char* dns) {
  uint32_t a = 0, g = 0, m = 0, d = 0;
  if (!parseIpv4(ip, &a) || !parseIpv4(gw, &g) || !parseIpv4(mask, &m))
    return STATIC_IP_BAD_FORMAT;
  const char *db, *de;
  trimView(dns ? dns : "", &db, &de);
  const bool hasDns = de > db;
  if (hasDns && !parseIpv4(dns, &d)) return STATIC_IP_BAD_FORMAT;
  return staticIpCheck(a, g, m, d, hasDns);
}

const char* staticIpResultText(StaticIpResult r) {
  switch (r) {
    case STATIC_IP_OK:         return "ok";
    case STATIC_IP_BAD_ADDR:   return "IP address is not a usable host address";
    case STATIC_IP_BAD_MASK:   return "subnet mask must be contiguous, /1 to /30";
    case STATIC_IP_BAD_GW:     return "gateway must be another host on the same subnet";
    case STATIC_IP_BAD_DNS:    return "DNS server is not a usable address";
    case STATIC_IP_BAD_FORMAT: return "every address must be four numbers 0-255, like 192.0.2.10";
  }
  return "invalid";
}

// The userinfo's '@' in `url`, or null; *auth is set to the authority start.
// The authority ends at the first '/' only: that is where HTTPClient's
// beginInternal ends it, and it sends everything before an '@' in it as
// credentials -- a '?' or '#' in a password included (R3-S5). Redacting at
// the last '@' hides a password holding one, and at worst a little more.
static const char* userinfoAt(const char* url, const char** auth) {
  const char* sep = url ? strstr(url, "://") : nullptr;
  if (!sep) return nullptr;
  *auth = sep + 3;
  const char* at = nullptr;
  for (const char* p = *auth; *p && *p != '/'; p++)
    if (*p == '@') at = p;
  return at;
}

void httpUrlRedact(const char* url, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!url) return;
  size_t o = 0;
  auto put = [&](const char* b, const char* e) {
    for (const char* p = b; p < e && o + 1 < cap; p++) out[o++] = *p;
  };
  const char* end = url + strlen(url);
  const char* auth = nullptr;
  const char* at = userinfoAt(url, &auth);
  if (at) {
    put(url, auth);
    put(at + 1, end);
  } else {
    put(url, end);
  }
  out[o] = 0;
}

bool httpUrlHasUserinfo(const char* url) {
  const char* auth = nullptr;
  return userinfoAt(url, &auth) != nullptr;
}

FeedUrlAction feedUrlDecide(const char* stored, const char* submitted) {
  if (!submitted) return FEED_URL_INVALID;
  const char *b, *e;
  trimView(submitted, &b, &e);
  const size_t n = (size_t)(e - b);
  char sub[AR_URL_MAX + 2];
  if (n == 0 || n > AR_URL_MAX) return FEED_URL_INVALID;
  memcpy(sub, b, n);
  sub[n] = 0;
  if (stored && *stored) {
    // Only the redacted echo keeps (R3-S4). For a URL without credentials it
    // IS the stored URL; for one with them, an exact match used to keep as
    // well, and KEEP answers differently from SET without a password -- an
    // unthrottled yes/no on a guessed user:pass. Sent with credentials, the
    // URL is a change, right or wrong.
    char red[AR_URL_MAX + 1];
    httpUrlRedact(stored, red, sizeof(red));
    if (!strcmp(red, sub)) return FEED_URL_KEEP;
  }
  return httpUrlValid(sub) ? FEED_URL_SET : FEED_URL_INVALID;
}

bool feedUrlFromPanel(const char* entered, char* out, size_t cap) {
  if (!out || !cap) return false;
  out[0] = 0;
  if (!entered) return false;
  const char *b, *e;
  trimView(entered, &b, &e);
  const size_t n = (size_t)(e - b);
  if (n == 0) return false;
  const bool hasScheme = (n >= 7 && !strncmp(b, "http://", 7)) ||
                         (n >= 8 && !strncmp(b, "https://", 8));
  const char* prefix = hasScheme ? "" : "http://";   // bare host/IP entries are fine
  const size_t total = strlen(prefix) + n;
  if (total > AR_URL_MAX || total + 1 > cap) return false;
  char buf[AR_URL_MAX + 1];
  memcpy(buf, prefix, strlen(prefix));
  memcpy(buf + strlen(prefix), b, n);
  buf[total] = 0;
  if (!httpUrlValid(buf)) return false;
  memcpy(out, buf, total + 1);
  return true;
}

MqttUriAction mqttUriDecidePanel(const char* entered) {
  if (!entered) return MQTT_URI_CLEAR;
  const char *b, *e;
  trimView(entered, &b, &e);
  if (b == e) return MQTT_URI_CLEAR;
  // No stored value to compare against: on the panel an unchanged entry is
  // simply set again.
  return mqttUriDecide(nullptr, entered);
}

FeedUrlAction feedUrlDecidePanel(const char* stored, const char* entered, char* out,
                                 size_t cap) {
  if (!feedUrlFromPanel(entered, out, cap)) return FEED_URL_INVALID;
  if (stored && httpUrlHasUserinfo(stored)) {
    char red[AR_URL_MAX + 1];
    httpUrlRedact(stored, red, sizeof(red));
    if (!strcmp(red, out)) return FEED_URL_KEEP;
  }
  return FEED_URL_SET;
}
