// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// req_gate.cpp — see req_gate.h. Reads only within [peek, peek+n); never
// assumes a terminator.
#include "req_gate.h"
#include "multipart.h"
#include <stdint.h>
#include <string.h>
#include <strings.h>

static ReqGateResult verdict(ReqGateVerdict v, int status) {
  ReqGateResult r = {};
  r.verdict = v;
  r.status = status;
  return r;
}

// Index of "\r\n" at or after `from`, below `lim`; -1 if absent.
static long findCrlf(const char* p, size_t from, size_t lim) {
  for (size_t i = from; i + 1 < lim; i++)
    if (p[i] == '\r' && p[i + 1] == '\n') return (long)i;
  return -1;
}

static bool isBodyMethod(const char* m, size_t len) {
  return (len == 4 && !memcmp(m, "POST", 4)) || (len == 3 && !memcmp(m, "PUT", 3)) ||
         (len == 5 && !memcmp(m, "PATCH", 5)) || (len == 6 && !memcmp(m, "DELETE", 6));
}

static bool nameIs(const char* p, size_t len, const char* name) {
  return strlen(name) == len && !strncasecmp(p, name, len);
}

// The core's String::trim() set: isspace() in the C locale.
static bool coreSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// R4-S1. A whitelist, not a test for "multipart/": the R3-S1 blacklist missed
// the core's wider trim, and a whitelist cannot miss a spelling it has never
// seen. These are the types the console and the API send; the core reads all
// of them as a plain Content-Length body, which the gate has already bounded.
bool reqBodyTypeAllowed(const char* v, size_t len) {
  while (len && coreSpace(*v)) { v++; len--; }
  while (len && coreSpace(v[len - 1])) len--;
  if (!len) return true;                                // none, or blank
  static const char* const kTypes[] = {"application/x-www-form-urlencoded",
                                       "application/json", "text/plain"};
  for (const char* t : kTypes) {
    const size_t tl = strlen(t);
    if (len >= tl && !strncasecmp(v, t, tl) &&
        (len == tl || v[tl] == ';' || coreSpace(v[tl])))
      return true;
  }
  return false;
}

// R4-S1. The core reads a header line up to '\r' and then discards up to
// '\n', so a bare CR hides the rest of a line -- or a whole header -- from
// one parser and not the other. Every CR must start a CRLF, every LF end one,
// and no other control byte (HT aside) may appear (RFC 9112 2.2, 5.5).
static bool headFramed(const char* p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const unsigned char c = (unsigned char)p[i];
    if (c == '\r') {
      if (i + 1 >= n || p[i + 1] != '\n') return false;
      i++;
    } else if ((c < 0x20 && c != '\t') || c == 0x7f) {
      return false;                                     // bare LF, NUL, VT, FF, ...
    }
  }
  return true;
}

// Host, Origin and the Sec-Fetch-* trio: the first copy is kept, and the
// return value counts a repeat (1) so the upload route can refuse it.
static unsigned noteSpan(const char* line, size_t nameLen, size_t off, size_t len,
                         ReqGateResult* r) {
  static const struct { const char* name; ReqSpan ReqGateResult::*field; } kSpans[] = {
      {"Host", &ReqGateResult::host},
      {"Origin", &ReqGateResult::origin},
      {"Sec-Fetch-Site", &ReqGateResult::fetchSite},
      {"Sec-Fetch-Mode", &ReqGateResult::fetchMode},
      {"Sec-Fetch-Dest", &ReqGateResult::fetchDest},
  };
  for (const auto& k : kSpans) {
    if (!nameIs(line, nameLen, k.name)) continue;
    ReqSpan& s = r->*k.field;
    if (s.off) return 1;
    s = {off, len};
    return 0;
  }
  return 0;
}

// Request line: METHOD SP /target SP HTTP/x.y. Sets the method and the path
// (target up to '?'). WebServer splits on spaces and drops unknown methods,
// so anything else is refused here before it costs a parse.
static bool parseRequestLine(const char* p, size_t len, size_t* mLen,
                             const char** path, size_t* pathLen) {
  size_t i = 0;
  while (i < len && p[i] >= 'A' && p[i] <= 'Z') i++;
  if (i == 0 || i > 7 || i >= len || p[i] != ' ') return false;
  *mLen = i;
  const size_t t = ++i;
  if (t >= len || p[t] != '/') return false;
  while (i < len && p[i] != ' ') i++;
  if (i >= len) return false;
  *path = p + t;
  size_t pl = i - t;
  for (size_t k = 0; k < pl; k++)
    if (p[t + k] == '?') { pl = k; break; }
  *pathLen = pl;
  return len - i > 5 && !memcmp(p + i + 1, "HTTP/", 5);
}

// Strict decimal Content-Length; false on anything but digits. Values beyond
// any cap saturate rather than overflow.
static bool parseLength(const char* p, size_t len, size_t* out) {
  while (len && (*p == ' ' || *p == '\t')) { p++; len--; }
  while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
  if (!len) return false;
  // 64-bit accumulator saturating at 1e12: size_t is 32 bits on the ESP32,
  // and a length that wrapped there would sail under every cap.
  uint64_t v = 0;
  for (size_t i = 0; i < len; i++) {
    if (p[i] < '0' || p[i] > '9') return false;
    if (v < 1000000000000ULL) v = v * 10 + (uint64_t)(p[i] - '0');
  }
  *out = v > (uint64_t)SIZE_MAX ? SIZE_MAX : (size_t)v;
  return true;
}

ReqGateResult reqGateInspect(const char* peek, size_t n, size_t avail,
                             uint32_t elapsedMs, const ReqGateLimits& lim) {
  const bool late = elapsedMs >= lim.deadlineMs;
  if (n > lim.headMax) n = lim.headMax;
  // More queued than the peek returned: the peek has hit a segment boundary
  // (lwIP peeks one segment), so waiting cannot reveal more of the head.
  // n > 0 is the fix for the v7.3.0 414: an EMPTY peek is never evidence of
  // truncation, because a request that lands between the peek and the count
  // (lwIP fills the socket from the other core) reads as "nothing peeked,
  // ~150 counted" -- what the panel answered 414 to a 150-byte GET
  // /api/state, 1 time in 400. With nothing peeked there is nothing to judge,
  // so it waits, under the same deadline, whichever order the caller used.
  // Counting before the peek (web_gate.cpp) is defence in depth on top.
  const bool truncated = n > 0 && avail > n;

  // 1. The request line.
  const size_t lineLim = n < lim.lineMax ? n : lim.lineMax;
  const long le = findCrlf(peek, 0, lineLim);
  if (le < 0) {
    if (n >= lim.lineMax || truncated) return verdict(RG_REJECT, 414);
    return late ? verdict(RG_REJECT, 408) : verdict(RG_WAIT, 0);
  }
  size_t mLen = 0, pathLen = 0;
  const char* path = nullptr;
  if (!parseRequestLine(peek, (size_t)le, &mLen, &path, &pathLen))
    return verdict(RG_REJECT, 400);

  // 2. The whole head, through the blank line.
  size_t headLen = 0;
  if (le + 3 < (long)n && peek[le + 2] == '\r' && peek[le + 3] == '\n') {
    headLen = (size_t)le + 4;                         // no header lines at all
  } else {
    for (size_t i = (size_t)le; i + 3 < n; i++)
      if (!memcmp(peek + i, "\r\n\r\n", 4)) { headLen = i + 4; break; }
  }
  if (!headLen) {
    if (n >= lim.headMax || truncated) return verdict(RG_REJECT, 431);
    return late ? verdict(RG_REJECT, 408) : verdict(RG_WAIT, 0);
  }

  if (!headFramed(peek, headLen)) return verdict(RG_REJECT, 400);

  // 3. Header lines: count, Content-Length, Transfer-Encoding, Authorization.
  ReqGateResult r = verdict(RG_PASS, 0);
  r.headLen = headLen;
  bool haveLen = false;
  bool badType = false;         // a Content-Type off the R4-S1 whitelist
  unsigned count = 0;
  unsigned repeats = 0;         // a second copy of a header the upload pre-auth reads
  unsigned types = 0;
  ReqSpan type = {0, 0};
  size_t pos = (size_t)le + 2;
  while (pos + 2 <= headLen - 2) {
    const long e = findCrlf(peek, pos, headLen);
    if (e < 0) break;
    const size_t lineLen = (size_t)e - pos;
    if (lineLen == 0) break;
    if (++count > lim.headerMax) return verdict(RG_REJECT, 431);
    const char* line = peek + pos;
    const char* colon = (const char*)memchr(line, ':', lineLen);
    if (!colon || colon == line) return verdict(RG_REJECT, 400);
    const size_t nameLen = (size_t)(colon - line);
    const char* val = colon + 1;
    size_t valLen = lineLen - nameLen - 1;
    while (valLen && (*val == ' ' || *val == '\t')) { val++; valLen--; }
    if (nameIs(line, nameLen, "Content-Length")) {
      size_t v = 0;
      if (!parseLength(val, valLen, &v)) return verdict(RG_REJECT, 400);
      if (haveLen && v != r.contentLength) return verdict(RG_REJECT, 400);
      haveLen = true;
      r.contentLength = v;
    } else if (nameIs(line, nameLen, "Transfer-Encoding")) {
      return verdict(RG_REJECT, 501);                 // WebServer cannot read chunked bodies
    } else if (nameIs(line, nameLen, "Content-Type")) {
      // Every copy counts: the core keeps a multipart one through a later
      // type it does not recognise.
      if (!reqBodyTypeAllowed(val, valLen)) badType = true;
      if (!types++) type = {(size_t)(val - peek), valLen};
    } else if (nameIs(line, nameLen, "Authorization")) {
      if (r.authOff) repeats++;
      r.authOff = (size_t)(val - peek);
      r.authLen = valLen;
    } else {
      repeats += noteSpan(line, nameLen, (size_t)(val - peek), valLen, &r);
    }
    pos = (size_t)e + 2;
  }

  // 4. The body. GET and friends: the core never reads one, so neither do we.
  if (!isBodyMethod(peek, mLen)) return r;
  const size_t upLen = strlen(lim.uploadPath);
  r.upload = pathLen == upLen && !memcmp(path, lim.uploadPath, upLen);
  if (r.upload) {
    // R3-S7: the body is read by logic/multipart under deadlines, after the
    // pre-auth has passed this head (web_gate.cpp), never by _parseForm.
    if (mLen != 4 || memcmp(peek, "POST", 4)) return verdict(RG_REJECT, 405);
    if (!haveLen) return verdict(RG_REJECT, 411);
    if (r.contentLength > lim.uploadMax) return verdict(RG_REJECT, 413);
    if (repeats || types > 1) return verdict(RG_REJECT, 400);
    const char* tv = peek + type.off;
    if (!types || !mpIsFormData(tv, type.len)) return verdict(RG_REJECT, 415);
    size_t bOff = 0, bLen = 0;
    if (!mpBoundaryOf(tv, type.len, &bOff, &bLen) || !mpBoundaryValid(tv + bOff, bLen))
      return verdict(RG_REJECT, 400);
    r.boundary = {type.off + bOff, bLen};
    return r;
  }
  // R3-S1, R4-S1: _parseForm runs before any handler or guard() and can wait
  // 5 s per read, forever, on a body it does not understand. Only /update
  // takes multipart, and web_gate reads that one itself. Everything else
  // must name a type on the whitelist, or none.
  if (badType) return verdict(RG_REJECT, 415);
  if (r.contentLength > lim.bodyMax) return verdict(RG_REJECT, 413);
  if (avail >= headLen + r.contentLength) return r;
  return late ? verdict(RG_REJECT, 408) : verdict(RG_WAIT, 0);
}

size_t reqGateAvail(bool countOk, long count, size_t peeked) {
  if (!countOk || count < 0) return peeked;
  const size_t c = (size_t)count;
  return c < peeked ? peeked : c;
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Base64 of `in` into out (cap must hold 4*ceil(n/3)+1). Returns the length.
static size_t b64(const unsigned char* in, size_t n, char* out) {
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    const unsigned v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0) |
                       (i + 2 < n ? in[i + 2] : 0);
    out[o++] = kB64[(v >> 18) & 63];
    out[o++] = kB64[(v >> 12) & 63];
    out[o++] = i + 1 < n ? kB64[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < n ? kB64[v & 63] : '=';
  }
  out[o] = 0;
  return o;
}

bool basicAuthMatches(const char* hdr, size_t len, const char* user, const char* pass) {
  if (!hdr || !user || !pass || len < 6 || strncasecmp(hdr, "Basic ", 6)) return false;
  const char* got = hdr + 6;
  size_t gotLen = len - 6;
  while (gotLen && *got == ' ') { got++; gotLen--; }
  unsigned char cred[160];
  const size_t ul = strlen(user), pl = strlen(pass);
  if (ul + 1 + pl > sizeof(cred)) return false;
  memcpy(cred, user, ul);
  cred[ul] = ':';
  memcpy(cred + ul + 1, pass, pl);
  char want[220];
  const size_t wl = b64(cred, ul + 1 + pl, want);
  // Constant time over the expected length; a length mismatch still walks it.
  unsigned diff = (unsigned)(gotLen ^ wl);
  for (size_t i = 0; i < wl; i++) diff |= (unsigned)(want[i] ^ (i < gotLen ? got[i] : 0));
  return diff == 0;
}
