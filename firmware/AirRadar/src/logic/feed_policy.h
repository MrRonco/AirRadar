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

enum FeedOutcome : uint8_t {
  FEED_OK,            // parsed
  FEED_UNREACHABLE,   // no connection, DNS, timeout before a status line
  FEED_HTTP_ERROR,    // the server answered, but not 200 (wrong path: 404)
  FEED_BAD_BODY,      // 200, and the body was not a usable feed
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

// HTTPClient's GET() result -> outcome, before the body is looked at.
// Negative codes are transport errors; 200 means "now parse".
FeedOutcome feedOutcomeFromCode(int httpCode, bool parsedOk);
