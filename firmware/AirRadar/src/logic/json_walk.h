// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// json_walk.h — just enough JSON structure to stream an array element by
// element (security review C7).
//
// Why: v7.2.6 deserialised the whole aircraft.json into one 64 KB document.
// The filter drops keys, not aircraft, so every aircraft in the feed -- in
// range or not -- cost its slots and strings, and a busy sky (~310 typical
// records; ~120 with a full aircraft database, measured) overflowed it. The
// feeder now finds the "aircraft" (readsb) or "ac" (the readsb /v2 API that
// adsb.lol serves) array itself and hands ArduinoJson one element at a time,
// so the budget is per aircraft and the feed may be any length.
//
// Byte-at-a-time state machines: the caller reads, these decide. No
// allocation, no ArduinoJson, so they are host-testable (rule 2).
#pragma once
#include <stddef.h>
#include <stdint.h>

enum JsonScan : uint8_t { JSCAN_MORE, JSCAN_FOUND, JSCAN_FAIL };

// Finds the '[' that opens the top-level "aircraft" or "ac" array. Tolerates
// any whitespace ("aircraft" : [ is how readsb writes it), skips every other
// top-level value however deep, and understands strings and escapes, so a key
// named "ac" inside a nested object or a string value does not match. Gives up
// after maxBytes (the arrays come after a few short fields in both dialects)
// or on anything that is not a JSON object.
struct JsonKeyFinder {
  size_t  maxBytes, seen;
  int     depth;              // 0 before the root '{', 1 inside it
  bool    inStr, esc;
  bool    strAtTop;           // the string being read began at depth 1
  bool    keyPending;         // a depth-1 string just ended: ':' makes it a key
  bool    wantArray;          // matched key + ':' seen: next must be '['
  char    buf[10];            // the depth-1 string, if it fits
  uint8_t len;
  bool    overflow;
  uint8_t which;              // 1 = "aircraft", 2 = "ac" (valid when FOUND)
};
void     jsonKeyFinderInit(JsonKeyFinder& f, size_t maxBytes);
// c is a byte, or -1 for end of input / timeout (always FAIL).
JsonScan jsonKeyFinderFeed(JsonKeyFinder& f, int c);

// Between elements. jsonFirstFeed is for the bytes right after '[':
//   whitespace -> MORE, ']' -> END (empty), '{' -> NEXT (the caller must give
//   that '{' back to the element parser), anything else -> BAD.
// jsonSepFeed is for the bytes after an element:
//   whitespace -> MORE, ',' -> NEXT, ']' -> END, anything else -> BAD.
// After a ',' the caller uses jsonFirstFeed again, which also rejects "[1,]".
enum JsonSep : uint8_t { JSEP_MORE, JSEP_NEXT, JSEP_END, JSEP_BAD };
JsonSep jsonFirstFeed(int c, bool afterComma);
JsonSep jsonSepFeed(int c);
