// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_accept.cpp — see feed_accept.h.
#include "feed_accept.h"
#include "geo.h"
#include "text_valid.h"

int feedAcceptPlane(const FeedCandidate& c, bool local, double homeLat, double homeLon,
                    float rangeKm, NearestSet& near, FeedTally& tally) {
  if (!c.hasLatLon) return -1;
  // is<float>() is TRUE for 1e999 (+inf) and for 500: a position must be
  // finite and on the globe before it is trusted with a distance (C3/S11).
  if (!geoLatLonValid(c.lat, c.lon)) return -1;
  if (local && c.seenPosS > AR_SEENPOS_SKIP_S) return -1;   // our coast logic owns it
  // S9: the hex is the track's identity key (selection, logos, MQTT, the
  // API). Anything that is not an ICAO address is not an aircraft we can
  // track: drop it, do not repair it.
  char hexOk[8];
  if (!textHexClean(c.hex ? c.hex : "", hexOk)) return -1;
  tally.heard++;                            // aircraft with a live position
  const float d = geoDistanceKm(homeLat, homeLon, c.lat, c.lon);
  if (!geoWithinRange(d, rangeKm)) return -1;               // NaN fails this
  tally.inRange++;                          // the honest count, cap or no cap
  return nearestOffer(near, d);
}
