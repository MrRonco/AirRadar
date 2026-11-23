// Host tests for logic/wx_retry (code review round 2, N2): weather polls
// every AR_POLL_WEATHER_MS after an answer, but after ANY non-answer (a lost
// TLS race, a transport error, a header or body cut, an HTTP error, a
// payload without its block) it asks again soon, so one bad minute does not
// leave the card blank for 15 min. Failures back off from AR_WX_FAIL_MS (60 s,
// review round 3, N6: a half-dead host held the TLS slot 25 s of every 55 s);
// a lost race, or a task that never started (N5), waits AR_WX_RETRY_MS and
// does not touch the backoff.
#include "minitest.h"
#include "logic/wx_retry.h"

static WxRetry freshWx() {
  WxRetry r;
  wxRetryInit(r);
  return r;
}

TEST(wx_retry_an_answer_waits_the_full_cadence) {
  WxRetry r = freshWx();
  CHECK_EQ(wxRetryAfterMs(r, WXO_OK), (uint32_t)AR_POLL_WEATHER_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_OK), (uint32_t)AR_POLL_WEATHER_MS);
}

TEST(wx_retry_a_failure_retries_soon_and_backs_off) {
  WxRetry r = freshWx();
  uint32_t want = AR_WX_FAIL_MS;
  for (int i = 0; i < 12; i++) {
    CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), want);
    want = want * 2 > AR_POLL_WEATHER_MS ? (uint32_t)AR_POLL_WEATHER_MS : want * 2;
  }
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_POLL_WEATHER_MS);   // capped
  // An answer forgets the history.
  CHECK_EQ(wxRetryAfterMs(r, WXO_OK), (uint32_t)AR_POLL_WEATHER_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_WX_FAIL_MS);
}

TEST(wx_retry_a_lost_race_retries_soon_without_backing_off) {
  WxRetry r = freshWx();
  for (int i = 0; i < 5; i++) CHECK_EQ(wxRetryAfterMs(r, WXO_DEFERRED), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_WX_FAIL_MS);
  // Between failures a lost race neither resets nor advances the backoff.
  CHECK_EQ(wxRetryAfterMs(r, WXO_DEFERRED), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)(2 * AR_WX_FAIL_MS));
  CHECK(AR_WX_RETRY_MS < AR_WX_FAIL_MS);
  CHECK(AR_WX_FAIL_MS < AR_POLL_WEATHER_MS);
}

// N5: a spawn that failed (heap pressure) used to keep the full 15 min it had
// already stamped. It asks again soon, and like a lost race it is not the
// provider's fault, so it neither resets nor advances the backoff.
TEST(wx_retry_a_task_that_never_started_retries_soon_without_backing_off) {
  WxRetry r = freshWx();
  for (int i = 0; i < 5; i++) CHECK_EQ(wxRetryAfterMs(r, WXO_NOT_STARTED), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_WX_FAIL_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_NOT_STARTED), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)(2 * AR_WX_FAIL_MS));
}

TEST(wx_retry_an_unknown_outcome_is_a_failure) {
  WxRetry r = freshWx();
  CHECK_EQ(wxRetryAfterMs(r, (WxOutcome)77), (uint32_t)AR_WX_FAIL_MS);
  CHECK_EQ(wxRetryAfterMs(r, (WxOutcome)77), (uint32_t)(2 * AR_WX_FAIL_MS));
}
