// Host tests for logic/wx_retry (code review round 2, N2): weather polls
// every AR_POLL_WEATHER_MS after an answer, but after ANY non-answer (a lost
// TLS race, a transport error, a header or body cut, an HTTP error, a
// payload without its block) it asks again soon, so one bad minute does not
// leave the card blank for 15 min. Failures back off; a lost race does not.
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
  uint32_t want = AR_WX_RETRY_MS;
  for (int i = 0; i < 12; i++) {
    CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), want);
    want = want * 2 > AR_POLL_WEATHER_MS ? (uint32_t)AR_POLL_WEATHER_MS : want * 2;
  }
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_POLL_WEATHER_MS);   // capped
  // An answer forgets the history.
  CHECK_EQ(wxRetryAfterMs(r, WXO_OK), (uint32_t)AR_POLL_WEATHER_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_WX_RETRY_MS);
}

TEST(wx_retry_a_lost_race_retries_soon_without_backing_off) {
  WxRetry r = freshWx();
  for (int i = 0; i < 5; i++) CHECK_EQ(wxRetryAfterMs(r, WXO_DEFERRED), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)AR_WX_RETRY_MS);
  // Between failures a lost race neither resets nor advances the backoff.
  CHECK_EQ(wxRetryAfterMs(r, WXO_DEFERRED), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, WXO_FAILED), (uint32_t)(2 * AR_WX_RETRY_MS));
  CHECK(AR_WX_RETRY_MS < AR_POLL_WEATHER_MS);
}

TEST(wx_retry_an_unknown_outcome_is_a_failure) {
  WxRetry r = freshWx();
  CHECK_EQ(wxRetryAfterMs(r, (WxOutcome)77), (uint32_t)AR_WX_RETRY_MS);
  CHECK_EQ(wxRetryAfterMs(r, (WxOutcome)77), (uint32_t)(2 * AR_WX_RETRY_MS));
}
