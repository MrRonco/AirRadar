// Host tests for logic/auth_throttle: failed-login back-off (review S12).
#include "minitest.h"
#include "logic/auth_throttle.h"

static const AuthThrottleLimits kLim = {5, 30000, 900000, 900000};
static const uint32_t A = 0xC0000201, B = 0xC0000202;   // 192.0.2.1, .2 (TEST-NET-1)

TEST(free_failures_then_lockout) {
  AuthThrottle t;
  authThrottleInit(&t);
  uint32_t now = 1000, retry = 0;
  for (int i = 0; i < 5; i++) {
    CHECK(!authThrottleBlocked(&t, A, now, kLim, &retry));
    authThrottleFail(&t, A, now, kLim);
    now += 100;
  }
  CHECK(!authThrottleBlocked(&t, A, now, kLim, &retry));   // five free guesses
  authThrottleFail(&t, A, now, kLim);                      // the sixth locks
  CHECK(authThrottleBlocked(&t, A, now, kLim, &retry));
  CHECK_EQ(retry, 30u);
  CHECK(!authThrottleBlocked(&t, B, now, kLim, &retry));   // per client
  CHECK(authThrottleBlocked(&t, A, now + 29999, kLim, &retry));
  CHECK_EQ(retry, 1u);
  CHECK(!authThrottleBlocked(&t, A, now + 30000, kLim, &retry));
}

TEST(lockout_doubles_and_caps) {
  AuthThrottle t;
  authThrottleInit(&t);
  uint32_t now = 0, retry = 0;
  for (int i = 0; i < 6; i++) authThrottleFail(&t, A, now, kLim);
  CHECK(authThrottleBlocked(&t, A, now, kLim, &retry));
  CHECK_EQ(retry, 30u);
  now += 30000;
  authThrottleFail(&t, A, now, kLim);                      // 7th: 60 s
  CHECK(authThrottleBlocked(&t, A, now, kLim, &retry));
  CHECK_EQ(retry, 60u);
  for (int i = 0; i < 20; i++) { now += 900000 - 1; authThrottleFail(&t, A, now, kLim); }
  CHECK(authThrottleBlocked(&t, A, now, kLim, &retry));
  CHECK_EQ(retry, 900u);                                   // capped at 15 min
}

TEST(success_and_quiet_period_forget) {
  AuthThrottle t;
  authThrottleInit(&t);
  uint32_t retry = 0;
  for (int i = 0; i < 5; i++) authThrottleFail(&t, A, 0, kLim);
  authThrottleSuccess(&t, A);
  authThrottleFail(&t, A, 10, kLim);                       // starts from one again
  CHECK(!authThrottleBlocked(&t, A, 10, kLim, &retry));
  for (int i = 0; i < 4; i++) authThrottleFail(&t, B, 0, kLim);
  authThrottleFail(&t, B, 900000, kLim);                   // quiet 15 min: forgotten first
  authThrottleFail(&t, B, 900001, kLim);
  CHECK(!authThrottleBlocked(&t, B, 900001, kLim, &retry));
}

TEST(millis_wrap) {
  AuthThrottle t;
  authThrottleInit(&t);
  uint32_t retry = 0;
  const uint32_t now = 0xFFFFF000u;                        // 4 s before the wrap
  for (int i = 0; i < 6; i++) authThrottleFail(&t, A, now, kLim);
  CHECK(authThrottleBlocked(&t, A, now + 20000, kLim, &retry));   // wrapped, still locked
  CHECK_EQ(retry, 10u);
  CHECK(!authThrottleBlocked(&t, A, now + 30000, kLim, &retry));
}

TEST(full_table_never_evicts_a_locked_client) {
  AuthThrottle t;
  authThrottleInit(&t);
  uint32_t retry = 0;
  for (int i = 0; i < 6; i++) authThrottleFail(&t, A, 0, kLim);
  CHECK(authThrottleBlocked(&t, A, 0, kLim, &retry));
  for (uint32_t ip = 100; ip < 100 + 3 * AUTH_THROTTLE_SLOTS; ip++)
    authThrottleFail(&t, ip, 10, kLim);                    // flood of fresh addresses
  CHECK(authThrottleBlocked(&t, A, 20, kLim, &retry));
  authThrottleFail(&t, 0, 0, kLim);                        // no address: ignored
  CHECK(!authThrottleBlocked(&t, 0, 0, kLim, &retry));
  CHECK(!authThrottleBlocked(&t, B, 0, kLim, nullptr));
}

// More guessing addresses than slots must not buy an untracked ninth one.
TEST(every_slot_locked_fails_closed) {
  AuthThrottle t;
  authThrottleInit(&t);
  uint32_t retry = 0;
  for (uint32_t ip = 1; ip <= AUTH_THROTTLE_SLOTS; ip++)
    for (int i = 0; i < 6; i++) authThrottleFail(&t, ip, ip * 1000, kLim);
  authThrottleFail(&t, 999, 9000, kLim);                   // no slot to track it in
  CHECK(authThrottleBlocked(&t, 999, 9000, kLim, &retry));
  CHECK_EQ(retry, 22u);                                    // until the soonest (ip 1) expires
  CHECK(authThrottleBlocked(&t, 1, 9000, kLim, nullptr));
  CHECK(!authThrottleBlocked(&t, 999, 31000, kLim, nullptr));   // ip 1's lock ran out
}
