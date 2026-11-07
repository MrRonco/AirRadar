// Host tests for logic/feed_accept (R3-C5): the per-aircraft filters that were
// inside fetchParse()'s ArduinoJson lambda. Synthetic positions only.
#include <math.h>
#include "minitest.h"
#include "config.h"
#include "logic/feed_accept.h"

namespace {
const double kHomeLat = 10.0, kHomeLon = 20.0;   // synthetic, open ocean
FeedCandidate plane(double lat, double lon, const char* hex = "abc123", float seen = 1.0f) {
  FeedCandidate c;
  c.hasLatLon = true; c.lat = lat; c.lon = lon; c.seenPosS = seen; c.hex = hex;
  return c;
}
}  // namespace

TEST(feed_accept_takes_a_good_plane_and_counts_it) {
  NearestSet near; nearestInit(near, 4);
  FeedTally t = {0, 0};
  CHECK(feedAcceptPlane(plane(10.1, 20.1), true, kHomeLat, kHomeLon, 100, near, t) >= 0);
  CHECK_EQ(t.heard, 1);
  CHECK_EQ(t.inRange, 1);
  CHECK_EQ(near.n, 1);
}

TEST(feed_accept_drops_bad_positions_uncounted) {
  NearestSet near; nearestInit(near, 4);
  FeedTally t = {0, 0};
  FeedCandidate c = plane(10.1, 20.1);
  c.hasLatLon = false;
  CHECK_EQ(feedAcceptPlane(c, true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(feedAcceptPlane(plane(INFINITY, 20.1), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(feedAcceptPlane(plane(10.1, NAN), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(feedAcceptPlane(plane(91.0, 20.1), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(feedAcceptPlane(plane(10.1, -180.5), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(t.heard, 0);
  CHECK_EQ(t.inRange, 0);
  CHECK_EQ(near.n, 0);
}

TEST(feed_accept_stale_position_only_matters_for_our_own_feeder) {
  NearestSet near; nearestInit(near, 4);
  FeedTally t = {0, 0};
  const float stale = AR_SEENPOS_SKIP_S + 0.5f;
  CHECK_EQ(feedAcceptPlane(plane(10.1, 20.1, "abc123", stale), true, kHomeLat, kHomeLon, 100,
                           near, t), -1);
  CHECK_EQ(t.heard, 0);
  CHECK(feedAcceptPlane(plane(10.1, 20.1, "abc123", AR_SEENPOS_SKIP_S), true, kHomeLat,
                        kHomeLon, 100, near, t) >= 0);
  CHECK(feedAcceptPlane(plane(10.1, 20.1, "abc124", stale), false, kHomeLat, kHomeLon, 100,
                        near, t) >= 0);                       // cloud: not ours to judge
  CHECK_EQ(t.heard, 2);
}

TEST(feed_accept_needs_an_icao_hex) {
  NearestSet near; nearestInit(near, 4);
  FeedTally t = {0, 0};
  CHECK_EQ(feedAcceptPlane(plane(10.1, 20.1, ""), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(feedAcceptPlane(plane(10.1, 20.1, "abc12g"), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(feedAcceptPlane(plane(10.1, 20.1, "<b>"), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(t.heard, 0);
  CHECK(feedAcceptPlane(plane(10.1, 20.1, "ABC123"), true, kHomeLat, kHomeLon, 100, near, t) >= 0);
}

TEST(feed_accept_range_counts_heard_but_not_in_range) {
  NearestSet near; nearestInit(near, 4);
  FeedTally t = {0, 0};
  // ~1.1 degrees of latitude is ~122 km: outside a 100 km range
  CHECK_EQ(feedAcceptPlane(plane(11.1, 20.0), true, kHomeLat, kHomeLon, 100, near, t), -1);
  CHECK_EQ(t.heard, 1);
  CHECK_EQ(t.inRange, 0);
  CHECK(feedAcceptPlane(plane(10.8, 20.0), true, kHomeLat, kHomeLon, 100, near, t) >= 0);  // ~89 km
  CHECK_EQ(t.inRange, 1);
}

TEST(feed_accept_cap_keeps_the_nearest_and_counts_them_all) {
  NearestSet near; nearestInit(near, 2);
  FeedTally t = {0, 0};
  const char* hex[] = {"a00001", "a00002", "a00003", "a00004"};
  const double lat[] = {10.5, 10.4, 10.1, 10.6};   // 2nd and 3rd nearest arrive later
  int taken = 0;
  for (int i = 0; i < 4; i++)
    if (feedAcceptPlane(plane(lat[i], 20.0, hex[i]), true, kHomeLat, kHomeLon, 100, near, t) >= 0)
      taken++;
  CHECK_EQ(t.inRange, 4);
  CHECK_EQ(near.n, 2);
  CHECK_EQ(taken, 3);           // 10.6 arrives when both slots hold nearer planes
  // the two kept are the nearest: ~11 km and ~44 km
  float lo = near.dist[0] < near.dist[1] ? near.dist[0] : near.dist[1];
  float hi = near.dist[0] < near.dist[1] ? near.dist[1] : near.dist[0];
  CHECK(lo > 10.0f && lo < 12.5f);
  CHECK(hi > 43.0f && hi < 46.0f);
}
