// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_policy.h — which source the feeder tries next (security review C7).
//
// The cloud fallback is a point query: it sends the home latitude/longitude
// (to four decimals, ~11 m) to a third party. v7.2.6 fell back on ANY local
// failure, including a body that was simply too big to parse -- so a busy sky
// over a healthy feeder sent the owner's location out every poll. The cloud is
// now reached only when the local feeder could not be reached or refused the
// request; a feeder that answered 200 with a body we could not use is a
// local problem, reported as one, and never leaves the LAN.
#pragma once
#include <stdint.h>

// Why a body could not be used (net/feed_stream.h produces these). Here, not
// beside the parser, so the policy and the panel's wording are host-tested.
enum FeedParseErr : uint8_t {
  FPE_OK,
  FPE_NO_ARRAY,        // no top-level "aircraft"/"ac" array in the prefix
  FPE_TRUNCATED,       // input ended (or timed out) inside the array
  FPE_BAD_ELEMENT,     // an element that is not a JSON object
  FPE_ELEMENT_TOO_BIG, // one aircraft overflowed its document
  FPE_BAD_SEPARATOR,   // not ',' or ']' after an element
  FPE_NO_MEMORY,       // R2-C4: OUR allocation failed; the body was never read
};
// Stable token for logs and /metrics (airradar_feed_last_parse_error).
const char* feedParseErrName(FeedParseErr e);
// Short form for the Overview status row ("FEED · <token>"), "" for FPE_OK.
// At most AR_FEED_PANEL_TOKEN_MAX characters, inside font_micro13's subset.
const char* feedPanelToken(FeedParseErr e);

enum FeedOutcome : uint8_t {
  FEED_OK,            // parsed
  FEED_UNREACHABLE,   // no connection, DNS, timeout before a status line
  FEED_HTTP_ERROR,    // the server answered, but not 200 (wrong path: 404)
  FEED_BAD_BODY,      // 200, and the body was not a usable feed
  FEED_NOT_A_FEED,    // 200, and no aircraft array at all: likely the wrong
                      // page of the right host (R2-C4)
};

enum FeedNext : uint8_t {
  FEEDN_DONE,         // success: stop
  FEEDN_TRY_ALT,      // the /tar1090/data/ <-> /data/ sibling of the URL
  FEEDN_TRY_CLOUD,    // the local feeder is genuinely not there
  FEEDN_FAIL,         // stop and post a failure; no cloud, no second download
};

// After a local attempt. altAvailable: the URL has a sibling path; wasAlt:
// this attempt WAS the sibling.
FeedNext feedAfterLocal(FeedOutcome o, bool altAvailable, bool wasAlt);

// HTTPClient's GET() result and what parsing the body gave -> outcome.
// Negative codes are transport errors; for anything but 200, err is ignored.
FeedOutcome feedOutcomeFromCode(int httpCode, FeedParseErr err);

// What the local pass as a whole says, after the URL and then its sibling.
// The cloud decision is taken on this, so a 200 that was the wrong page can
// never reach the cloud just because the sibling path then 404s.
FeedOutcome feedCombineAlt(FeedOutcome primary, FeedOutcome alt);
