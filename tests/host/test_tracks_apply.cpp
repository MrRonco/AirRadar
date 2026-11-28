// Host tests for core/tracks.cpp tracksApplyPending() -- the REAL function,
// linked against desktop/shim (run_core binary). test_tracks.cpp exercises
// logic/track_evict through a hand-written model of the apply; the round-2
// review showed that deleting `inBatch[t] = true;` from the real pass 1 left
// that suite green (R2-C2). These drive the code the panel runs.
#include <Arduino.h>
#include <string.h>
#include "minitest.h"
#include "core_shim.h"
#include "core/state.h"
#include "core/tracks.h"

namespace {

// Synthetic: a home at 0 N 10 E and planes strung north of it, so a lower
// latitude is a nearer plane. Hex is a00000 + id -- no real airframe.
ApiPlane plane(int id, double lat) {
  ApiPlane p;
  memset(&p, 0, sizeof(p));
  snprintf(p.hex, sizeof(p.hex), "a%05x", id);
  p.lat = lat;
  p.lon = 10.0;
  return p;
}

double latOf(int i) { return 0.1 + 0.01 * i; }

void post(const ApiPlane* p, int n) {
  memcpy(g_pendingPlanes, p, sizeof(ApiPlane) * (size_t)n);
  g_pendingCount = n;
  g_pendingHeard = n;
  g_pendingInRange = n;
  g_pendingOk = true;
  g_pendingLocal = true;
  g_pendingReady = true;
}

int validCount() {
  int n = 0;
  for (int i = 0; i < AR_MAX_TRACKS; i++) n += g_tracks[i].valid;
  return n;
}

int countHex(int id) {
  char h[8];
  snprintf(h, sizeof(h), "a%05x", id);
  int n = 0;
  for (int i = 0; i < AR_MAX_TRACKS; i++) n += g_tracks[i].valid && !strcmp(g_tracks[i].hex, h);
  return n;
}
bool has(int id) { return countHex(id) == 1; }

// A full table of ids 0..39, applied at `ms`.
void fillTable(uint32_t ms) {
  memset(g_tracks, 0, sizeof(g_tracks));
  g_selHex[0] = 0;
  g_set.homeLat = 0.0;
  g_set.homeLon = 10.0;
  g_set.rangeKm = 250;
  ApiPlane b[AR_MAX_TRACKS];
  for (int i = 0; i < AR_MAX_TRACKS; i++) b[i] = plane(i, latOf(i));
  g_hostMs = ms;
  post(b, AR_MAX_TRACKS);
  tracksApplyPending();
}

// The nearest-40 batch after id `gone` left and id `fresh` arrived nearer.
int batchWithout(ApiPlane* out, int gone, int fresh) {
  int k = 0;
  out[k++] = plane(fresh, 0.05);
  for (int i = 0; i < AR_MAX_TRACKS; i++)
    if (i != gone) out[k++] = plane(i, latOf(i));
  return k;
}

}  // namespace

// C10 on the real function: the nearer newcomer takes the slot of the plane
// that left the nearest 40, and nothing is dropped.
TEST(tracks_apply_nearer_newcomer_displaces_departed) {
  fillTable(1000);
  CHECK_EQ(validCount(), AR_MAX_TRACKS);
  const uint32_t ev0 = tracksEvictedCount(), dr0 = tracksDroppedCount();
  ApiPlane c[AR_MAX_TRACKS];
  const int k = batchWithout(c, 0, 1000);
  g_hostMs = 9000;                        // one poll later
  post(c, k);
  CHECK(tracksApplyPending());
  CHECK(has(1000));
  CHECK(!has(0));
  CHECK_EQ(validCount(), AR_MAX_TRACKS);
  CHECK_EQ(tracksEvictedCount() - ev0, 1u);
  CHECK_EQ(tracksDroppedCount() - dr0, 0u);
}

// The same batch landing in the same millisecond as the last one: every age
// ties at 0, so only pass 1's in-batch mark keeps a batch member (here the
// farthest, id 39) from being chosen over the plane that actually left. This
// is the mutant the review found the suite blind to.
TEST(tracks_apply_never_evicts_a_batch_member_on_an_age_tie) {
  fillTable(1000);
  ApiPlane c[AR_MAX_TRACKS];
  const int k = batchWithout(c, 0, 1000);
  post(c, k);                             // g_hostMs unchanged
  tracksApplyPending();
  for (int i = 1; i < AR_MAX_TRACKS; i++) CHECK(has(i));
  CHECK(has(1000));
  CHECK(!has(0));
}

// A feed that repeats a NEW hex in one batch: one slot, merged, and the rest of
// the batch still fits.
TEST(tracks_apply_duplicate_new_hex_takes_one_slot) {
  fillTable(1000);
  ApiPlane d[AR_MAX_TRACKS];
  int k = 0;
  d[k++] = plane(2000, 0.02);
  d[k++] = plane(2000, 0.021);
  for (int i = 2; i < AR_MAX_TRACKS; i++) d[k++] = plane(i, latOf(i));
  g_hostMs = 9000;
  post(d, k);
  tracksApplyPending();
  CHECK_EQ(countHex(2000), 1);
  for (int i = 2; i < AR_MAX_TRACKS; i++) CHECK(has(i));
  // 39 distinct planes, one slot needed: exactly one of the two that left
  // (ids 0 and 1) is displaced; the other coasts until its own timeout.
  CHECK_EQ(validCount(), AR_MAX_TRACKS);
  CHECK_EQ((int)has(0) + (int)has(1), 1);
  CHECK_EQ(tracksDroppedCount(), 0u);
}

// The selection survives while any other non-batch track can go...
TEST(tracks_apply_selection_kept_while_another_can_go) {
  fillTable(1000);
  strcpy(g_selHex, "a00000");             // id 0, about to leave the batch
  ApiPlane c[AR_MAX_TRACKS];
  int k = 0;
  c[k++] = plane(1000, 0.05);
  for (int i = 0; i < AR_MAX_TRACKS - 2; i++)  // ids 0..37: 38 and 39 left
    if (i != 0) c[k++] = plane(i, latOf(i));
  g_hostMs = 9000;
  post(c, k);
  tracksApplyPending();
  CHECK(has(0));                          // selected, not in batch, but kept
  CHECK_EQ((const char*)g_selHex, "a00000");
  CHECK(has(1000));
}

// ... and is given up only when it is the one track the batch no longer has.
TEST(tracks_apply_selection_evicted_only_as_last_resort) {
  fillTable(1000);
  strcpy(g_selHex, "a00000");
  ApiPlane c[AR_MAX_TRACKS];
  const int k = batchWithout(c, 0, 1000);
  g_hostMs = 9000;
  post(c, k);
  tracksApplyPending();
  CHECK(!has(0));
  CHECK_EQ((const char*)g_selHex, "");
  CHECK(has(1000));
}

// A known hex is merged in place, not given a second slot.
TEST(tracks_apply_known_hex_merges) {
  fillTable(1000);
  ApiPlane b[AR_MAX_TRACKS];
  for (int i = 0; i < AR_MAX_TRACKS; i++) b[i] = plane(i, latOf(i) + 0.001);
  g_hostMs = 9000;
  post(b, AR_MAX_TRACKS);
  tracksApplyPending();
  CHECK_EQ(validCount(), AR_MAX_TRACKS);
  Track* t = tracksFindByHex("a00005");
  CHECK(t != nullptr);
  if (t) CHECK(t->lat == latOf(5) + 0.001 && t->lastApiMs == 9000u);
}
