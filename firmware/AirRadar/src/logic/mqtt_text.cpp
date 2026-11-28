// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// mqtt_text.cpp — see mqtt_text.h.
#include "mqtt_text.h"
#include <string.h>

static const char kUnparseable[] = "(unparseable uri)";

// Bounded appender: always terminated, silently truncates.
struct Out {
  char*  p;
  size_t cap, n;
  void add(const char* s, size_t len) {
    for (size_t i = 0; i < len && n + 1 < cap; i++) p[n++] = s[i];
    if (cap) p[n] = '\0';
  }
  void add(const char* s) { add(s, strlen(s)); }
};

static bool schemeOk(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '+' || c == '.' || c == '-';
}
static bool hostOk(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '.' || c == '-' || c == ':' || c == '[' || c == ']';
}
static bool allOf(const char* s, size_t n, bool (*ok)(char)) {
  if (n == 0) return false;
  for (size_t i = 0; i < n; i++)
    if (!ok(s[i])) return false;
  return true;
}
static bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Same split as mqttParseUri(): credentials end at the LAST '@' (a password
// may contain '@'), a path starts at the first '/' after that.
void mqttUriForLog(const char* uri, char* out, size_t cap) {
  Out o = {out, cap, 0};
  if (cap) out[0] = '\0';
  const char* sep = uri ? strstr(uri, "://") : nullptr;
  if (!sep) { o.add(kUnparseable); return; }
  const size_t schemeLen = (size_t)(sep - uri);
  if (allOf(uri, schemeLen, schemeOk)) o.add(uri, schemeLen);
  else o.add("?");
  o.add("://");
  const char* auth = sep + 3;
  const char* at = strrchr(auth, '@');
  if (at) auth = at + 1;
  size_t authLen = strcspn(auth, "/?#");
  // host[:port], with an IPv6 literal in brackets.
  size_t hostLen = authLen;
  if (auth[0] == '[') {
    const char* rb = (const char*)memchr(auth, ']', authLen);
    if (rb) hostLen = (size_t)(rb - auth) + 1;
  } else {
    const char* colon = (const char*)memchr(auth, ':', authLen);
    if (colon) hostLen = (size_t)(colon - auth);
  }
  if (allOf(auth, hostLen, hostOk)) o.add(auth, hostLen);
  else o.add("?");
  if (hostLen < authLen && auth[hostLen] == ':') {
    o.add(":");
    const char* port = auth + hostLen + 1;
    const size_t portLen = authLen - hostLen - 1;
    if (allOf(port, portLen, isDigit)) o.add(port, portLen);
    else o.add("?");
  }
}

static bool payloadOk(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == ' ' || c == '.' || c == '_' || c == '-';
}

bool mqttSafeText(const char* in, char* out, size_t cap) {
  if (!out || cap == 0) return false;
  out[0] = '\0';
  if (!in) return false;
  size_t n = 0;
  for (; *in && n + 1 < cap; in++) {
    if (!payloadOk(*in)) continue;
    if (*in == ' ' && n == 0) continue;     // leading spaces
    out[n++] = *in;
  }
  while (n > 0 && out[n - 1] == ' ') n--;   // trailing (callsigns are padded)
  out[n] = '\0';
  return n > 0;
}
