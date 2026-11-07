// Host tests for logic/write_limit (review R2-S3): unauthenticated settings
// writes cannot drive map refetches, flash writes or NVS writes faster than
// about one every few seconds.
#include "minitest.h"
#include "logic/write_limit.h"

static const WriteLimitCfg kCfg = {3000, 60000};

// The reviewer's case: 20 alternating location changes in 60 s.
TEST(twenty_home_moves_in_a_minute_give_one_refetch) {
  WriteLimiter w;
  writeLimitInit(&w);
  int applied = 0;
  for (int i = 0; i < 20; i++) {
    const uint32_t now = 1000 + (uint32_t)i * 3000;     // one every 3 s, inside the minute
    if (writeLimitAllow(&w, now, false, true, kCfg, nullptr)) {
      writeLimitNote(&w, now, false, true);
      applied++;
    }
  }
  CHECK_EQ(applied, 1);
}

TEST(other_writes_are_spaced_not_blocked) {
  WriteLimiter w;
  writeLimitInit(&w);
  uint32_t retry = 0;
  CHECK(writeLimitAllow(&w, 0, false, false, kCfg, &retry));
  writeLimitNote(&w, 0, false, false);
  CHECK(!writeLimitAllow(&w, 1000, false, false, kCfg, &retry));
  CHECK_EQ(retry, 2u);
  CHECK(writeLimitAllow(&w, 3000, false, false, kCfg, &retry));
  writeLimitNote(&w, 3000, false, false);
  // A home move right after an ordinary write still waits the short gap...
  CHECK(!writeLimitAllow(&w, 4000, false, true, kCfg, &retry));
  // ...and then only the short gap: no move has happened yet.
  CHECK(writeLimitAllow(&w, 6000, false, true, kCfg, &retry));
  writeLimitNote(&w, 6000, false, true);
  CHECK(!writeLimitAllow(&w, 30000, false, true, kCfg, &retry));
  CHECK_EQ(retry, 36u);
  CHECK(writeLimitAllow(&w, 30000, false, false, kCfg, &retry));   // a label toggle is fine
  CHECK(writeLimitAllow(&w, 66000, false, true, kCfg, &retry));
}

TEST(authenticated_writes_are_never_limited_and_not_counted) {
  WriteLimiter w;
  writeLimitInit(&w);
  for (uint32_t t = 0; t < 10; t++) {
    CHECK(writeLimitAllow(&w, t, true, true, kCfg, nullptr));
    writeLimitNote(&w, t, true, true);
  }
  CHECK(writeLimitAllow(&w, 10, false, true, kCfg, nullptr));    // nothing recorded
}

TEST(millis_wrap) {
  WriteLimiter w;
  writeLimitInit(&w);
  uint32_t retry = 0;
  const uint32_t t0 = 0xFFFFF000u;
  writeLimitNote(&w, t0, false, true);
  CHECK(!writeLimitAllow(&w, t0 + 30000, false, true, kCfg, &retry));   // wrapped
  CHECK_EQ(retry, 30u);
  CHECK(writeLimitAllow(&w, t0 + 60000, false, true, kCfg, &retry));
}
