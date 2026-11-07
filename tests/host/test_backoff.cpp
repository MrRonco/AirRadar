// Host tests for logic/backoff.
#include "minitest.h"
#include "logic/backoff.h"

TEST(backoff_doubles_to_cap) {
  Backoff b;
  backoffInit(b, 1000, 5000);
  CHECK(backoffReady(b, 0));
  backoffFail(b, 0);
  CHECK(!backoffReady(b, 999));
  CHECK(backoffReady(b, 1000));
  backoffFail(b, 1000);                 // waits 2000
  CHECK(!backoffReady(b, 2999));
  CHECK(backoffReady(b, 3000));
  backoffFail(b, 3000);                 // 4000
  backoffFail(b, 7000);                 // 5000 (capped from 8000)
  CHECK_EQ(b.untilMs, 12000u);
  backoffFail(b, 12000);                // stays at the cap
  CHECK_EQ(b.untilMs, 17000u);
  CHECK_EQ((int)b.fails, 5);
  backoffReset(b);
  CHECK(backoffReady(b, 12001));
  CHECK_EQ((int)b.fails, 0);
  CHECK_EQ(b.curMs, 1000u);
}

TEST(backoff_survives_millis_wrap) {
  Backoff b;
  backoffInit(b, 1000, 60000);
  const uint32_t nearWrap = 0xFFFFFF00u;
  backoffFail(b, nearWrap);             // until wraps past zero
  CHECK(!backoffReady(b, nearWrap + 10));
  CHECK(!backoffReady(b, 0x00000010u));
  CHECK(backoffReady(b, nearWrap + 1000));
}

TEST(backoff_degenerate_parameters) {
  Backoff b;
  backoffInit(b, 0, 0);                 // base clamps to 1, cap to base
  CHECK_EQ(b.baseMs, 1u);
  CHECK_EQ(b.capMs, 1u);
  backoffInit(b, 0x80000000u, 0xFFFFFFFFu);
  backoffFail(b, 0);
  backoffFail(b, 0);                    // 2^32 would overflow; capped instead
  CHECK_EQ(b.curMs, 0xFFFFFFFFu);
  for (int i = 0; i < 70000; i++) backoffFail(b, 0);
  CHECK_EQ((int)b.fails, 65535);        // saturates
}
