// Host tests for logic/track_evict (B10: security review C10).
#include <math.h>
#include <string.h>
#include <algorithm>
#include <vector>
#include "minitest.h"
#include "logic/track_evict.h"
#include "config.h"

TEST(evict_prefers_free_then_stalest_then_farthest) {
  EvictCand c[4] = {
      {true, false, false, 5000, 10.0f},
      {false, false, false, 0, 0.0f},
      {true, false, false, 30000, 5.0f},
      {true, true, false, 59000, 99.0f},     // in the batch: never
  };
  CHECK_EQ(trackEvictPick(c, 4), 1);           // free slot first
  c[1].valid = true; c[1].inBatch = true;
  CHECK_EQ(trackEvictPick(c, 4), 2);           // stalest outside the batch
  c[0].ageMs = 30000; c[0].distKm = 50.0f;
  CHECK_EQ(trackEvictPick(c, 4), 0);           // tie on age: farthest
  c[0].distKm = NAN;
  c[2].distKm = 1000.0f;
  CHECK_EQ(trackEvictPick(c, 4), 0);           // NaN counts as farthest
}

TEST(evict_selected_only_as_last_resort) {
  EvictCand c[3] = {
      {true, true, false, 0, 1.0f},
      {true, false, true, 50000, 80.0f},        // selected, stale
      {true, false, false, 1000, 2.0f},
  };
  CHECK_EQ(trackEvictPick(c, 3), 2);
  c[2].inBatch = true;
  CHECK_EQ(trackEvictPick(c, 3), 1);           // nothing else left
  c[1].inBatch = true;
  CHECK_EQ(trackEvictPick(c, 3), -1);          // everything is in the batch
  CHECK_EQ(trackEvictPick(c, 0), -1);
}

// The C10 scenario end to end on a model of tracksApplyPending: a full
// table of 40 tracks, then a batch in which one aircraft has left the
// nearest 40 and a nearer new one has arrived. The table must end up holding
// exactly the batch.
TEST(apply_full_table_takes_the_nearer_newcomer) {
  const int N = AR_MAX_TRACKS;
  struct T { bool valid; int id; uint32_t lastMs; float dist; };
  std::vector<T> tab(N);
  for (int i = 0; i < N; i++) tab[i] = {true, i, 0, 10.0f + i};
  std::vector<int> batch;                       // ids 1..39 still near, 1000 new
  for (int i = 1; i < N; i++) batch.push_back(i);
  batch.push_back(1000);
  const uint32_t now = 2000;
  std::vector<bool> inBatch(N, false);
  std::vector<int> fresh;
  for (int id : batch) {                        // pass 1: merge existing
    bool found = false;
    for (int s = 0; s < N; s++)
      if (tab[s].valid && tab[s].id == id) { tab[s].lastMs = now; inBatch[s] = true; found = true; }
    if (!found) fresh.push_back(id);
  }
  int dropped = 0;
  for (int id : fresh) {                        // pass 2: place newcomers
    std::vector<EvictCand> c(N);
    for (int s = 0; s < N; s++)
      c[s] = {tab[s].valid, (bool)inBatch[s], false, now - tab[s].lastMs, tab[s].dist};
    const int s = trackEvictPick(c.data(), N);
    if (s < 0) { dropped++; continue; }
    tab[s] = {true, id, now, 1.0f};
    inBatch[s] = true;
  }
  CHECK_EQ(dropped, 0);
  std::vector<int> ids;
  for (auto& t : tab) if (t.valid) ids.push_back(t.id);
  std::sort(ids.begin(), ids.end());
  std::vector<int> want = batch;
  std::sort(want.begin(), want.end());
  CHECK(ids == want);
}
