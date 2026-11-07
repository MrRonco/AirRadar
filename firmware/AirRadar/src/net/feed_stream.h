// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_stream.h — stream a JSON feed's aircraft array one element at a time
// (security review C7). See logic/json_walk.h for why.
//
// A header-only template over any byte reader with `int read()` (a byte, or
// -1 for end/timeout) and `size_t readBytes(char*, size_t)` -- the interface
// ArduinoJson accepts as a custom reader. The firmware passes a Stream
// adapter; tests/host/test_feed_stream_json.cpp passes a string. ArduinoJson is the only
// dependency, so this stays out of logic/ (rule 2), but no Arduino types are
// named here.
#pragma once
#include <ArduinoJson.h>
#include <stddef.h>
#include "../logic/json_walk.h"

enum FeedParseErr : uint8_t {
  FPE_OK,
  FPE_NO_ARRAY,        // no top-level "aircraft"/"ac" array in the prefix
  FPE_TRUNCATED,       // input ended (or timed out) inside the array
  FPE_BAD_ELEMENT,     // an element that is not a JSON object
  FPE_ELEMENT_TOO_BIG, // one aircraft overflowed its document
  FPE_BAD_SEPARATOR,   // not ',' or ']' after an element
};

inline const char* feedParseErrName(FeedParseErr e) {
  switch (e) {
    case FPE_OK:              return "ok";
    case FPE_NO_ARRAY:        return "no_aircraft_array";
    case FPE_TRUNCATED:       return "truncated";
    case FPE_BAD_ELEMENT:     return "bad_element";
    case FPE_ELEMENT_TOO_BIG: return "element_too_big";
    case FPE_BAD_SEPARATOR:   return "bad_separator";
  }
  return "?";
}

// The per-element filter: the fields parsePlane() reads, nothing else. Here
// rather than in feeder.cpp so the host test parses with the very filter the
// device uses -- the element budget below was measured against it.
inline void feedFillFilter(JsonObject f) {
  f["hex"] = true; f["flight"] = true; f["lat"] = true; f["lon"] = true;
  f["alt_baro"] = true; f["alt_geom"] = true; f["gs"] = true; f["track"] = true;
  f["t"] = true; f["category"] = true; f["baro_rate"] = true; f["geom_rate"] = true;
  f["squawk"] = true; f["r"] = true; f["seen_pos"] = true;
  // v7 enrichment (aircraft DB fields; absent on some feeds — parsed defensively)
  f["desc"] = true; f["ownOp"] = true; f["year"] = true; f["dbFlags"] = true;
  f["nav_altitude_mcp"] = true;
}

struct FeedParseResult {
  FeedParseErr err;
  int          elements;   // parsed and handed to the callback
};

// One byte of pushback in front of a reader: the element parser must see the
// '{' that jsonFirstFeed() had to read to recognise it.
template <class R>
class PushbackReader {
 public:
  explicit PushbackReader(R& r) : r_(r) {}
  int read() {
    if (have_) { have_ = false; return back_; }
    return r_.read();
  }
  size_t readBytes(char* buf, size_t n) {
    size_t i = 0;
    if (n && have_) { buf[i++] = (char)back_; have_ = false; }
    return i < n ? i + r_.readBytes(buf + i, n - i) : i;
  }
  void unread(int c) { back_ = c; have_ = true; }
 private:
  R&   r_;
  int  back_ = 0;
  bool have_ = false;
};

// Find the array, then deserialise each element into `elem` (cleared each
// time) with `filter`, and call onElement(JsonObject) for it. The document
// budget is therefore per aircraft: the feed may be any length.
template <class Reader, class OnElement>
FeedParseResult feedParseArray(Reader& in, JsonDocument& elem, const JsonDocument& filter,
                               size_t scanMax, OnElement onElement) {
  FeedParseResult res = {FPE_OK, 0};
  JsonKeyFinder kf;
  jsonKeyFinderInit(kf, scanMax);
  for (;;) {
    const JsonScan s = jsonKeyFinderFeed(kf, in.read());
    if (s == JSCAN_FOUND) break;
    if (s == JSCAN_FAIL) { res.err = FPE_NO_ARRAY; return res; }
  }
  PushbackReader<Reader> pb(in);
  bool afterComma = false;
  for (;;) {
    int c = pb.read();
    const JsonSep first = jsonFirstFeed(c, afterComma);
    if (first == JSEP_MORE) continue;
    if (first == JSEP_END) return res;
    if (first == JSEP_BAD) { res.err = c < 0 ? FPE_TRUNCATED : FPE_BAD_ELEMENT; return res; }
    pb.unread(c);
    const DeserializationError e =
        deserializeJson(elem, pb, DeserializationOption::Filter(filter));
    if (e == DeserializationError::NoMemory) { res.err = FPE_ELEMENT_TOO_BIG; return res; }
    if (e == DeserializationError::IncompleteInput) { res.err = FPE_TRUNCATED; return res; }
    if (e || !elem.is<JsonObject>()) { res.err = FPE_BAD_ELEMENT; return res; }
    onElement(elem.as<JsonObject>());
    res.elements++;
    for (;;) {
      c = pb.read();
      const JsonSep sep = jsonSepFeed(c);
      if (sep == JSEP_MORE) continue;
      if (sep == JSEP_END) return res;
      if (sep == JSEP_BAD) { res.err = c < 0 ? FPE_TRUNCATED : FPE_BAD_SEPARATOR; return res; }
      break;                              // ',': the next element
    }
    afterComma = true;
  }
}
