// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// feed_sanitize.h — what the feeder parser keeps, and in what shape.
//
// The parse itself needs ArduinoJson and stays in net/feeder.cpp; the
// decisions about the values it produced live here, host-tested.
#pragma once
#include "../core/types.h"

// Keeps the N nearest of a stream of candidates. The feeder used to keep the
// first N in JSON order; then it kept the nearest by tracking the farthest
// kept slot -- which a NaN distance pinned for good, because nothing compares
// greater than NaN (C3). Non-finite or negative distances are refused.
struct NearestSet {
  int   cap, n, far;
  float dist[AR_MAX_TRACKS];
};
void nearestInit(NearestSet& s, int cap);   // cap clamped to [0, AR_MAX_TRACKS]
// The slot to (over)write with this candidate, or -1 to skip it.
int  nearestOffer(NearestSet& s, float distKm);

// A copy of p with every numeric field the UI casts to int bounded: speed
// [0, AR_FEED_GS_MAX_KT], track wrapped to [0,360), vertical rate clamped,
// altitudes outside [AR_FEED_ALT_MIN_FT, AR_FEED_ALT_MAX_FT] made unknown (-1).
// Non-finite floats become 0. Position is NOT touched: an invalid position
// means the plane is dropped (geoLatLonValid), not repaired.
ApiPlane feedClampNumbers(const ApiPlane& p);

// S9: every string field held to its alphabet (logic/text_valid.h). The hex
// is lower-cased; a plane whose hex is invalid must already have been dropped
// by the caller (textHexClean), since the hex is the track's identity.
ApiPlane feedCleanStrings(const ApiPlane& in);
