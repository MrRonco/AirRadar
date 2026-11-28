// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_accept.h — which aircraft from a feed are kept (review R3-C5).
//
// These decisions lived in the ArduinoJson lambda inside fetchParse(), where
// no host test could reach them: removing the position check from the lambda
// failed nothing. The lambda now only lifts the fields out of the JSON object;
// everything that decides is here, with plain types in and out.
#pragma once
#include "feed_sanitize.h"

struct FeedCandidate {
  bool        hasLatLon;   // both "lat" and "lon" present as numbers
  double      lat, lon;
  float       seenPosS;    // "seen_pos", or a large value when absent
  const char* hex;         // "hex", or "" when absent; never null
};

// Running counts for the poll, for /metrics and the "N of M" disclosure.
struct FeedTally {
  int heard;     // a live, valid position and an ICAO hex
  int inRange;   // ...and within the range: the honest count, cap or no cap
};

// The NearestSet slot to write this aircraft into, or -1 to drop it. In order:
// a finite on-globe position (C3/S11), a fresh position when the feed is our
// own feeder (our coast logic owns stale ones), an ICAO hex (S9, the track's
// identity: dropped, not repaired), the range (NaN-proof), the nearest-N cap.
int feedAcceptPlane(const FeedCandidate& c, bool local, double homeLat, double homeLon,
                    float rangeKm, NearestSet& near, FeedTally& tally);
