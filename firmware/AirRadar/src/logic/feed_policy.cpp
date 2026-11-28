// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_policy.cpp — see feed_policy.h.
#include "feed_policy.h"

FeedNext feedAfterLocal(FeedOutcome o, bool altAvailable, bool wasAlt) {
  switch (o) {
    case FEED_OK:       return FEEDN_DONE;
    // The feeder is there and answered. Neither the sibling path (a second
    // full download of the same oversized body) nor the cloud (the home
    // position, to a third party) can fix what it sent.
    case FEED_BAD_BODY: return FEEDN_FAIL;
    // R2-C4: no array at all is most often the wrong one of /data/ and
    // /tar1090/data/ -- what the sibling path is for. Never the cloud: the
    // feeder answered.
    case FEED_NOT_A_FEED: return (altAvailable && !wasAlt) ? FEEDN_TRY_ALT : FEEDN_FAIL;
    case FEED_UNREACHABLE:
    case FEED_HTTP_ERROR:
      return (altAvailable && !wasAlt) ? FEEDN_TRY_ALT : FEEDN_TRY_CLOUD;
  }
  return FEEDN_FAIL;
}

FeedOutcome feedOutcomeFromCode(int httpCode, FeedParseErr err) {
  if (httpCode <= 0) return FEED_UNREACHABLE;
  if (httpCode != 200) return FEED_HTTP_ERROR;
  if (err == FPE_OK) return FEED_OK;
  return err == FPE_NO_ARRAY ? FEED_NOT_A_FEED : FEED_BAD_BODY;
}

static bool answered(FeedOutcome o) { return o == FEED_BAD_BODY || o == FEED_NOT_A_FEED; }

// Whichever attempt got a 200 decides: the feeder is there, so the pass is a
// local fault and the cloud is not asked. The sibling's own body problem wins
// over the primary's "not a feed" -- it was the real feed, and its fault is
// the one worth reporting.
FeedOutcome feedCombineAlt(FeedOutcome primary, FeedOutcome alt) {
  if (alt == FEED_OK) return FEED_OK;
  if (alt == FEED_BAD_BODY) return alt;
  if (answered(primary)) return primary;
  return alt;
}

const char* feedParseErrName(FeedParseErr e) {
  switch (e) {
    case FPE_OK:              return "ok";
    case FPE_NO_ARRAY:        return "no_aircraft_array";
    case FPE_TRUNCATED:       return "truncated";
    case FPE_BAD_ELEMENT:     return "bad_element";
    case FPE_ELEMENT_TOO_BIG: return "element_too_big";
    case FPE_BAD_SEPARATOR:   return "bad_separator";
    case FPE_NO_MEMORY:       return "no_memory";
  }
  return "?";
}

// What the owner does next differs: NO ARRAY -> check the URL; CUT OFF ->
// the feeder or the link is slow; BAD JSON -> the feeder's output; TOO BIG ->
// one aircraft's database strings; NO RAM -> this device.
const char* feedPanelToken(FeedParseErr e) {
  switch (e) {
    case FPE_OK:              return "";
    case FPE_NO_ARRAY:        return "NO ARRAY";
    case FPE_TRUNCATED:       return "CUT OFF";
    case FPE_BAD_ELEMENT:
    case FPE_BAD_SEPARATOR:   return "BAD JSON";
    case FPE_ELEMENT_TOO_BIG: return "TOO BIG";
    case FPE_NO_MEMORY:       return "NO RAM";
  }
  return "";
}
