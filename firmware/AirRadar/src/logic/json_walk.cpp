// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// json_walk.cpp — see json_walk.h.
#include "json_walk.h"
#include <string.h>

static bool isWs(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

void jsonKeyFinderInit(JsonKeyFinder& f, size_t maxBytes) {
  memset(&f, 0, sizeof(f));
  f.maxBytes = maxBytes;
}

static uint8_t matchKey(const JsonKeyFinder& f) {
  if (f.overflow) return 0;
  if (f.len == 8 && !memcmp(f.buf, "aircraft", 8)) return 1;
  if (f.len == 2 && !memcmp(f.buf, "ac", 2)) return 2;
  return 0;
}

static JsonScan inString(JsonKeyFinder& f, char c) {
  if (f.esc) {
    f.esc = false;
    f.overflow = true;                    // an escaped key is never one of ours
  } else if (c == '\\') {
    f.esc = true;
  } else if (c == '"') {
    f.inStr = false;
    f.keyPending = f.strAtTop;            // a ':' next makes it a key
  } else if (f.strAtTop) {
    if (f.len < sizeof(f.buf)) f.buf[f.len++] = c;
    else f.overflow = true;
  }
  return JSCAN_MORE;
}

JsonScan jsonKeyFinderFeed(JsonKeyFinder& f, int c) {
  if (c < 0 || ++f.seen > f.maxBytes) return JSCAN_FAIL;
  if (f.inStr) return inString(f, (char)c);
  if (isWs(c)) return JSCAN_MORE;
  if (f.wantArray) {
    f.wantArray = false;
    if (c == '[') return JSCAN_FOUND;     // "aircraft": null etc. falls through
  }
  if (f.keyPending) {
    f.keyPending = false;
    if (c == ':') {
      f.which = matchKey(f);
      f.wantArray = f.which != 0;
      return JSCAN_MORE;
    }
  }
  if (f.depth == 0) {
    if (c != '{') return JSCAN_FAIL;      // the feed is an object or nothing
    f.depth = 1;
    return JSCAN_MORE;
  }
  switch (c) {
    case '"':
      f.inStr = true;
      f.strAtTop = (f.depth == 1);
      f.len = 0;
      f.overflow = false;
      break;
    case '{': case '[':
      f.depth++;
      break;
    case '}': case ']':
      if (--f.depth <= 0) return JSCAN_FAIL;   // root closed: no array
      break;
    default:
      break;                              // numbers, literals, ',' and ':'
  }
  return JSCAN_MORE;
}

JsonSep jsonFirstFeed(int c, bool afterComma) {
  if (isWs(c)) return JSEP_MORE;
  if (c == ']') return afterComma ? JSEP_BAD : JSEP_END;
  if (c == '{') return JSEP_NEXT;
  return JSEP_BAD;
}

JsonSep jsonSepFeed(int c) {
  if (isWs(c)) return JSEP_MORE;
  if (c == ',') return JSEP_NEXT;
  if (c == ']') return JSEP_END;
  return JSEP_BAD;
}
