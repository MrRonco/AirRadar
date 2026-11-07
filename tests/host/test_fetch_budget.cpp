// Host tests for logic/fetch_budget and logic/tls_policy (B9: security
// review C8 -- per-read timeouts only, and the map holding the TLS slot for
// all 15 tiles).
#include "minitest.h"
#include "logic/fetch_budget.h"
#include "config.h"
#include "logic/tls_policy.h"

// The reviewer's drip: one byte every 3 s against a 4 s per-read timeout
// never trips the per-read timeout. With a 10 s total the fetch gives up by
// 10 s however long the body is.
TEST(budget_drip_server_gives_up_within_total) {
  FetchBudget b;
  budgetStart(b, 1000, 10000, 4000, 0);
  uint32_t now = 1000, stoppedAt = 0;
  for (int i = 0; i < 1000 && !stoppedAt; i++) {
    for (int ms = 0; ms < 3000; ms += 10) {
      now += 10;
      if (budgetCheck(b, now) != BUDGET_OK) { stoppedAt = now; break; }
    }
    if (!stoppedAt) budgetGot(b, now, 1);
  }
  printf("    drip 1 B / 3 s: stopped after %u ms, %zu B\n", (unsigned)(stoppedAt - 1000), b.got);
  CHECK(stoppedAt != 0);
  CHECK(stoppedAt - 1000 <= 10000);
  CHECK_EQ((int)budgetCheck(b, stoppedAt), (int)BUDGET_TOTAL);
}

TEST(budget_idle_bytes_and_disabled_limits) {
  FetchBudget b;
  budgetStart(b, 0, 0, 500, 0);                 // no total limit
  CHECK_EQ((int)budgetCheck(b, 499), (int)BUDGET_OK);
  CHECK_EQ((int)budgetCheck(b, 500), (int)BUDGET_IDLE);
  budgetGot(b, 400, 10);
  CHECK_EQ((int)budgetCheck(b, 899), (int)BUDGET_OK);
  budgetStart(b, 0, 0, 0, 100);                 // byte cap only
  budgetGot(b, 1, 99);
  CHECK_EQ((int)budgetCheck(b, 1000000), (int)BUDGET_OK);
  budgetGot(b, 2, 1);
  CHECK_EQ((int)budgetCheck(b, 3), (int)BUDGET_BYTES);
  budgetStart(b, 0, 0, 0, 0);                   // nothing set: never stops
  CHECK_EQ((int)budgetCheck(b, 0xFFFFFFF0u), (int)BUDGET_OK);
}

TEST(budget_survives_millis_wrap) {
  FetchBudget b;
  budgetStart(b, 0xFFFFF000u, 10000, 0, 0);
  CHECK_EQ((int)budgetCheck(b, 0x00000100u), (int)BUDGET_OK);   // 4.3 s later
  CHECK_EQ((int)budgetCheck(b, 0x00001800u), (int)BUDGET_TOTAL); // 10.2 s later
}

TEST(budget_names) {
  CHECK(strcmp(budgetStopName(BUDGET_OK), "ok") == 0);
  CHECK(strcmp(budgetStopName(BUDGET_TOTAL), "deadline") == 0);
  CHECK(strcmp(budgetStopName(BUDGET_IDLE), "idle") == 0);
  CHECK(strcmp(budgetStopName(BUDGET_BYTES), "too_big") == 0);
  CHECK(strcmp(budgetStopName((BudgetStop)9), "?") == 0);
}

TEST(tls_policy_table) {
  CHECK_EQ((int)tlsDecide(false, false, false, true), (int)TLS_GRANT);
  CHECK_EQ((int)tlsDecide(true, false, true, true), (int)TLS_DENY_BUSY);
  CHECK_EQ((int)tlsDecide(false, false, false, false), (int)TLS_DENY_HEAP);
  CHECK_EQ((int)tlsDecide(false, false, true, false), (int)TLS_GRANT);   // feed: floor-exempt
  // An essential caller is waiting: the slot it was promised must not go to
  // an optional fetch that happened to ask first.
  CHECK_EQ((int)tlsDecide(false, true, false, true), (int)TLS_DENY_YIELD);
  CHECK_EQ((int)tlsDecide(false, true, true, true), (int)TLS_GRANT);
}

// Simulation of C8's starvation: the map task holds the slot for 15 tiles of
// 800 ms each and checks for a yield between tiles; optional fetches (logos,
// routes) ask for the slot every 10 ms and hold it 2 s when they get it; an
// essential feed fetch asks from t = 1,000 ms and waits up to 3 s. The feed
// must get the slot at the next tile boundary, not lose it to an optional
// fetch that happened to ask in the same instant.
TEST(tls_essential_gets_slot_between_tiles) {
  bool busy = false, yieldWanted = false, feedGot = false;
  int tile = 0;
  uint32_t feedAt = 0, optUntil = 0;
  bool mapHolds = (tlsDecide(busy, yieldWanted, false, true) == TLS_GRANT);
  bool optHolds = false;
  busy = mapHolds;
  for (uint32_t now = 10; now < 20000 && !feedGot; now += 10) {
    if (mapHolds && now % 800 == 0) {                      // a tile boundary
      tile++;
      if (yieldWanted || tile >= 15) { busy = false; mapHolds = false; }
    }
    if (optHolds && now >= optUntil) { busy = false; optHolds = false; }
    if (!optHolds && tlsDecide(busy, yieldWanted, false, true) == TLS_GRANT) {
      busy = true; optHolds = true; optUntil = now + 2000;  // optional asks first
    }
    if (now >= 1000 && now <= 4000) {
      if (tlsDecide(busy, yieldWanted, true, true) == TLS_GRANT) {
        busy = true; feedGot = true; feedAt = now; yieldWanted = false;
      } else {
        yieldWanted = true;
      }
    }
  }
  printf("    essential feed: %s at %u ms (asked at 1000)\n", feedGot ? "got the slot" : "starved",
         (unsigned)feedAt);
  CHECK(feedGot);
  CHECK(feedAt >= 1000 && feedAt - 1000 <= 800 + 10);
}

// ---- R2-C5: the hand-over costs the map a handshake per yield ----
namespace {
struct HandoverRun {
  int mapRehandshakes = 0;      // client.stop() + a new TLS session for the map
  int feedFetches = 0;
  uint32_t maxGapMs = 0;        // longest wait between two good feed fetches
  uint32_t mosaicsDoneAt = 0;
};

// Cloud-only unit, first boot: four mosaics back to back (the shown range and
// three prefetches), 15 tiles of 1.5 s each, a cloud poll every 8 s that takes
// 1.5 s itself. Real tlsDecide(); the feed's choice is tlsFeedShouldPreempt().
HandoverRun simulateFirstBoot() {
  HandoverRun r;
  const uint32_t kTileMs = 1500, kFeedMs = 1500, kPollMs = 8000;
  bool busy = false, yieldWanted = false;
  bool mapHolds = false, mapWantsBack = false, feedHolds = false, feedWaiting = false;
  int mosaic = 0, tile = 0;
  uint32_t tileDoneAt = 0, feedDoneAt = 0, nextPoll = 0, lastGood = 0;
  uint8_t deferred = 0;
  for (uint32_t now = 0; now < 10u * 60u * 1000u && mosaic < 4; now += 10) {
    // map task
    if (!mapHolds && tlsDecide(busy, yieldWanted, false, true) == TLS_GRANT) {
      busy = mapHolds = true;
      if (mapWantsBack) { r.mapRehandshakes++; mapWantsBack = false; }
      tileDoneAt = now + kTileMs;
    } else if (mapHolds && now >= tileDoneAt) {
      if (++tile == 15) { tile = 0; mosaic++; busy = mapHolds = false; continue; }
      if (yieldWanted) { busy = mapHolds = false; mapWantsBack = true; }  // yield here
      else tileDoneAt = now + kTileMs;
    }
    // feed task
    if (feedHolds && now >= feedDoneAt) {
      busy = feedHolds = false;
      r.feedFetches++;
      if (lastGood && now - lastGood > r.maxGapMs) r.maxGapMs = now - lastGood;
      lastGood = now;
    }
    if (!feedHolds && (feedWaiting || now >= nextPoll)) {
      if (!feedWaiting) nextPoll = now + kPollMs;
      if (tlsDecide(busy, yieldWanted, true, true) == TLS_GRANT) {
        busy = feedHolds = true; feedWaiting = yieldWanted = false; deferred = 0;
        feedDoneAt = now + kFeedMs;
      } else if (feedWaiting || tlsFeedShouldPreempt(deferred)) {
        feedWaiting = yieldWanted = true;
      } else {
        deferred++;                  // skip this poll; the next one preempts
      }
    }
    r.mosaicsDoneAt = now;
  }
  return r;
}
}  // namespace

// v7.3.0-rc1 preempted on every poll: each one cost the map a teardown and a
// fresh ~35 KB handshake (rule 11's fragmentation engine). Skipping one poll
// first halves that, and a skipped poll leaves tracks fresh: two cloud polls
// are 16 s, inside AR_STALE_TRACK_MS.
TEST(tls_feed_defers_one_poll_before_preempting) {
  const HandoverRun r = simulateFirstBoot();
  std::printf("    R2-C5 first boot: %d map re-handshakes, %d feed fetches, max gap %u ms,"
              " mosaics done at %u ms\n", r.mapRehandshakes, r.feedFetches,
              (unsigned)r.maxGapMs, (unsigned)r.mosaicsDoneAt);
  CHECK(r.mapRehandshakes <= 6);
  CHECK(r.maxGapMs < (uint32_t)AR_STALE_TRACK_MS);
  CHECK(!tlsFeedShouldPreempt(0));
  CHECK(tlsFeedShouldPreempt(AR_TLS_FEED_DEFER_POLLS));
  CHECK(tlsFeedShouldPreempt(255));
}
