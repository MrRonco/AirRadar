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
    case FEED_UNREACHABLE:
    case FEED_HTTP_ERROR:
      return (altAvailable && !wasAlt) ? FEEDN_TRY_ALT : FEEDN_TRY_CLOUD;
  }
  return FEEDN_FAIL;
}

FeedOutcome feedOutcomeFromCode(int httpCode, bool parsedOk) {
  if (httpCode <= 0) return FEED_UNREACHABLE;
  if (httpCode != 200) return FEED_HTTP_ERROR;
  return parsedOk ? FEED_OK : FEED_BAD_BODY;
}
