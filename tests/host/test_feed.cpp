// Host tests for logic/geo and logic/feed_sanitize (B4: security review C3
// and S11 -- non-finite or impossible numbers from the feeder).
#include <math.h>
#include <algorithm>
#include <vector>
#include "minitest.h"
#include "logic/geo.h"
#include "logic/feed_sanitize.h"

TEST(geo_latlon_rejects_nonfinite_and_impossible) {
  // ArduinoJson parses "lat":1e999 as +inf and is<float>() is true (S11).
  CHECK(!geoLatLonValid(INFINITY, 0));
  CHECK(!geoLatLonValid(-INFINITY, 0));
  CHECK(!geoLatLonValid(NAN, 0));
  CHECK(!geoLatLonValid(0, NAN));
  CHECK(!geoLatLonValid(0, INFINITY));
  CHECK(!geoLatLonValid(1e308, 0));
  CHECK(!geoLatLonValid(500, 0));       // finite but off the globe (C3)
  CHECK(!geoLatLonValid(90.0001, 0));
  CHECK(!geoLatLonValid(0, -180.0001));
  CHECK(geoLatLonValid(0, 0));
  CHECK(geoLatLonValid(90, 180));
  CHECK(geoLatLonValid(-90, -180));
  CHECK(geoLatLonValid(12.5, -34.25));
}

TEST(geo_within_range_rejects_nan) {
  // `d > range` is false for NaN, so v7.2.6 kept a NaN-distance plane as
  // "in range". The test must be written so NaN fails it.
  CHECK(!geoWithinRange(NAN, 100.0f));
  CHECK(!geoWithinRange(INFINITY, 100.0f));
  CHECK(!geoWithinRange(-1.0f, 100.0f));
  CHECK(!geoWithinRange(100.01f, 100.0f));
  CHECK(!geoWithinRange(1.0f, NAN));
  CHECK(geoWithinRange(100.0f, 100.0f));
  CHECK(geoWithinRange(0.0f, 100.0f));
}

// C3 (b): a NaN that landed in slot 0 pinned farIdx there, because nothing
// compares greater than NaN, and every nearer plane after it was dropped.
TEST(nearest_nan_cannot_pin_the_far_slot) {
  NearestSet s;
  nearestInit(s, 3);
  CHECK_EQ(nearestOffer(s, NAN), -1);
  CHECK_EQ(nearestOffer(s, -1.0f), -1);
  // R2-C2: +inf passes `d >= 0`, and the review's mutant dropping isfinite()
  // survived because nothing offered it. In a full set it would never be
  // kept, but into an empty one it is, and then pins the far slot exactly
  // as NaN did: every finite distance is nearer, so each replaces another.
  CHECK_EQ(nearestOffer(s, INFINITY), -1);
  CHECK_EQ(s.n, 0);
  CHECK(nearestOffer(s, 5.0f) >= 0);
  CHECK(nearestOffer(s, 6.0f) >= 0);
  CHECK(nearestOffer(s, 7.0f) >= 0);
  const int slot = nearestOffer(s, 1.0f);       // nearer than the worst kept
  CHECK(slot >= 0);
  CHECK_EQ(s.dist[slot], 1.0f);
  CHECK_EQ(nearestOffer(s, 9.0f), -1);          // farther than everything
  std::vector<float> kept(s.dist, s.dist + s.n);
  std::sort(kept.begin(), kept.end());
  CHECK_EQ((int)kept.size(), 3);
  CHECK_EQ(kept[0], 1.0f);
  CHECK_EQ(kept[1], 5.0f);
  CHECK_EQ(kept[2], 6.0f);
}

// The review's ask for C7 as well: 600 aircraft still yield the nearest 40.
TEST(nearest_keeps_exactly_the_nearest_cap) {
  std::vector<float> all;
  uint32_t x = 12345;                           // deterministic LCG
  for (int i = 0; i < 600; i++) {
    x = x * 1103515245u + 12345u;
    all.push_back((float)((x >> 8) % 100000) / 100.0f);
  }
  NearestSet s;
  nearestInit(s, AR_MAX_TRACKS);
  for (float d : all) {
    const int slot = nearestOffer(s, d);
    if (slot >= 0) CHECK_EQ(s.dist[slot], d);
  }
  std::vector<float> kept(s.dist, s.dist + s.n);
  std::sort(kept.begin(), kept.end());
  std::sort(all.begin(), all.end());
  CHECK_EQ((int)kept.size(), AR_MAX_TRACKS);
  for (int i = 0; i < AR_MAX_TRACKS; i++) CHECK_EQ(kept[i], all[i]);
}

TEST(nearest_cap_is_clamped) {
  NearestSet s;
  nearestInit(s, 1000);
  CHECK_EQ(s.cap, AR_MAX_TRACKS);
  nearestInit(s, -5);
  CHECK_EQ(s.cap, 0);
  CHECK_EQ(nearestOffer(s, 1.0f), -1);
}

static ApiPlane plane() {
  ApiPlane p;
  memset(&p, 0, sizeof(p));
  p.lat = 12.0; p.lon = 34.0;
  p.gsKt = 450; p.trackDeg = 90; p.altFt = 35000; p.vRateFpm = -500; p.navAltFt = 36000;
  return p;
}

// The UI casts these to int (ui_cards.cpp, ui_scope.cpp): (int)NaN and
// out-of-range float->int are undefined behaviour, so they are bounded once,
// at the wire, rather than at every cast.
TEST(feed_numbers_clamped_at_ingress) {
  const ApiPlane ok = feedClampNumbers(plane());
  CHECK_EQ(ok.gsKt, 450.0f);
  CHECK_EQ(ok.trackDeg, 90.0f);
  CHECK_EQ(ok.altFt, 35000);
  CHECK_EQ(ok.vRateFpm, -500);
  CHECK_EQ(ok.navAltFt, 36000);

  ApiPlane bad = plane();
  bad.gsKt = NAN; bad.trackDeg = INFINITY; bad.altFt = 9999999; bad.vRateFpm = -999999;
  bad.navAltFt = 7777777;
  const ApiPlane c = feedClampNumbers(bad);
  CHECK_EQ(c.gsKt, 0.0f);
  CHECK_EQ(c.trackDeg, 0.0f);
  CHECK_EQ(c.altFt, -1);                        // unknown, not a wild number
  CHECK_EQ(c.vRateFpm, -AR_FEED_VRATE_MAX_FPM);
  CHECK_EQ(c.navAltFt, -1);

  ApiPlane wrap = plane();
  wrap.gsKt = 1e9f; wrap.trackDeg = -90.0f; wrap.vRateFpm = 999999;
  const ApiPlane w = feedClampNumbers(wrap);
  CHECK_EQ(w.gsKt, (float)AR_FEED_GS_MAX_KT);
  CHECK_EQ(w.trackDeg, 270.0f);
  CHECK_EQ(w.vRateFpm, AR_FEED_VRATE_MAX_FPM);
  ApiPlane over = plane();
  over.trackDeg = 720.5f; over.gsKt = -3.0f; over.altFt = -5000;
  const ApiPlane o = feedClampNumbers(over);
  CHECK_EQ(o.trackDeg, 0.5f);
  CHECK_EQ(o.gsKt, 0.0f);
  CHECK_EQ(o.altFt, -1);
  // The input is not modified.
  CHECK_EQ(over.trackDeg, 720.5f);
}
