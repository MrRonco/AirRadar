// Host tests for logic/auth_throttle: failed-login back-off (review S12).
#include "minitest.h"
#include "logic/auth_throttle.h"
#include <string.h>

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

// --- review R2-S7 -------------------------------------------------------------
static const uint64_t kKey = 0x0123456789abcdefull;
static uint64_t cred(const char* s) { return authCredHash(s, strlen(s), kKey); }

// The stale-tab case: after a password change an open console keeps polling
// with the old credential. That is one wrong guess, however often it is sent.
TEST(a_repeated_wrong_credential_is_one_guess) {
  AuthThrottle t;
  authThrottleInit(&t);
  const uint64_t old = cred("Basic b2xkOm9sZA==");
  for (uint32_t now = 0; now < 600000; now += 2000) {
    CHECK(!authThrottleBlocked(&t, A, now, kLim, nullptr));
    authThrottleFail(&t, A, now, kLim, old);
  }
  CHECK(!authThrottleBlocked(&t, A, 600000, kLim, nullptr));
}

TEST(distinct_guesses_still_lock) {
  AuthThrottle t;
  authThrottleInit(&t);
  const char* guesses[] = {"Basic MQ==", "Basic Mg==", "Basic Mw==",
                           "Basic NA==", "Basic NQ==", "Basic Ng=="};
  for (const char* g : guesses) authThrottleFail(&t, A, 0, kLim, cred(g));
  CHECK(authThrottleBlocked(&t, A, 0, kLim, nullptr));
}

// Only an immediate repeat is free: two guesses in turn are each counted.
TEST(alternating_two_guesses_counts_both) {
  AuthThrottle t;
  authThrottleInit(&t);
  const uint64_t g1 = cred("Basic YTpi"), g2 = cred("Basic YTpj");
  for (int i = 0; i < 3; i++) {
    authThrottleFail(&t, A, 0, kLim, g1);
    authThrottleFail(&t, A, 0, kLim, g2);
  }
  CHECK(authThrottleBlocked(&t, A, 0, kLim, nullptr));
}

// Once locked, the stale tab's next poll after the lock runs out must not
// double it: the lock would otherwise climb to 15 minutes by itself.
TEST(a_repeat_after_a_lock_does_not_extend_it) {
  AuthThrottle t;
  authThrottleInit(&t);
  const char* guesses[] = {"Basic MQ==", "Basic Mg==", "Basic Mw==",
                           "Basic NA==", "Basic NQ==", "Basic Ng=="};
  for (const char* g : guesses) authThrottleFail(&t, A, 0, kLim, cred(g));
  CHECK(authThrottleBlocked(&t, A, 29999, kLim, nullptr));
  for (uint32_t now = 30000; now < 300000; now += 2000) {
    CHECK(!authThrottleBlocked(&t, A, now, kLim, nullptr));
    authThrottleFail(&t, A, now, kLim, cred("Basic Ng=="));
  }
}

TEST(credential_hash_is_keyed_and_never_zero) {
  CHECK(cred("x") != 0);
  CHECK(authCredHash("", 0, kKey) != 0);
  CHECK(authCredHash("", 0, 0) != 0);
  CHECK_EQ(cred("Basic YTpi"), cred("Basic YTpi"));
  CHECK(cred("Basic YTpi") != cred("Basic YTpj"));
  CHECK(authCredHash("Basic YTpi", 10, kKey) != authCredHash("Basic YTpi", 10, kKey + 1));
}

TEST(ipv4_key_matches_the_stored_address) {
  const uint8_t v4[4] = {192, 0, 2, 1};
  uint32_t asStored;
  memcpy(&asStored, v4, 4);
  CHECK_EQ(authAddrKey(v4, 4), asStored);
  CHECK_EQ(authAddrKey(v4, 3), 0u);
}

// The latent case: (uint32_t)IPAddress is 0 for IPv6, and 0 is never throttled.
TEST(an_ipv6_client_is_throttled) {
  const uint8_t v6a[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
  const uint8_t v6b[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
  const uint8_t zero[16] = {};
  const uint32_t ka = authAddrKey(v6a, 16), kb = authAddrKey(v6b, 16);
  CHECK(ka != 0);
  CHECK(kb != 0);
  CHECK(ka != kb);
  CHECK(authAddrKey(zero, 16) != 0);
  AuthThrottle t;
  authThrottleInit(&t);
  for (int i = 0; i < 6; i++) authThrottleFail(&t, ka, 0, kLim);
  CHECK(authThrottleBlocked(&t, ka, 0, kLim, nullptr));
  CHECK(!authThrottleBlocked(&t, kb, 0, kLim, nullptr));
}
