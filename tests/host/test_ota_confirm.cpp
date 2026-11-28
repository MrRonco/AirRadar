// Host tests for logic/ota_confirm: when a freshly installed image is marked
// valid (review S7a). The Arduino core marked every image valid before
// setup() ran, so the bootloader's rollback could never fire.
#include "minitest.h"
#include "logic/ota_confirm.h"

static OtaConfirmIn in(bool pending, bool wifi, uint32_t wifiSince, uint32_t now,
                       uint32_t passes = 1) {
  OtaConfirmIn i = {pending, passes, wifi, wifiSince, now, false, 0};
  return i;
}

TEST(nothing_to_do_unless_the_image_is_pending_verify) {
  CHECK_EQ(otaConfirmDecide(in(false, true, 0, 999999)), OTA_CONFIRM_NONE);
}

TEST(waits_for_a_full_loop_pass) {
  CHECK_EQ(otaConfirmDecide(in(true, true, 0, 60000, 0)), OTA_CONFIRM_WAIT);
}

TEST(confirms_after_wifi_has_been_up_for_the_settle_time) {
  CHECK_EQ(otaConfirmDecide(in(true, true, 5000, 5000 + AR_OTA_CONFIRM_SETTLE_MS - 1)),
           OTA_CONFIRM_WAIT);
  CHECK_EQ(otaConfirmDecide(in(true, true, 5000, 5000 + AR_OTA_CONFIRM_SETTLE_MS)),
           OTA_CONFIRM_NOW);
}

// A unit whose Wi-Fi is down (wrong password, router off) must still confirm,
// or its next power cut would silently roll it back.
TEST(confirms_without_wifi_after_the_timeout) {
  CHECK_EQ(otaConfirmDecide(in(true, false, 0, AR_OTA_CONFIRM_TIMEOUT_MS - 1)),
           OTA_CONFIRM_WAIT);
  CHECK_EQ(otaConfirmDecide(in(true, false, 0, AR_OTA_CONFIRM_TIMEOUT_MS)),
           OTA_CONFIRM_NOW);
}

TEST(millis_wrap_does_not_confirm_early) {
  const uint32_t since = 0xFFFFF000u;   // Wi-Fi came up just before the wrap
  CHECK_EQ(otaConfirmDecide(in(true, true, since, since + 100)), OTA_CONFIRM_WAIT);
  CHECK_EQ(otaConfirmDecide(in(true, true, since, (uint32_t)(since + AR_OTA_CONFIRM_SETTLE_MS))),
           OTA_CONFIRM_NOW);
}

// Review R2-S9: a failed mark-valid was logged and then forgotten, so a good
// image stayed PENDING_VERIFY and its next reboot rolled it back. It must be
// retried -- spaced out, because every attempt is an otadata flash write
// (rule 22) -- until it succeeds.
TEST(a_failed_mark_valid_is_retried_after_the_backoff) {
  OtaConfirmIn i = in(true, true, 0, 60000);
  i.markFailed = true;
  i.markFailedMs = 60000;
  CHECK_EQ(otaConfirmDecide(i), OTA_CONFIRM_WAIT);
  i.nowMs = 60000 + AR_OTA_CONFIRM_RETRY_MS - 1;
  CHECK_EQ(otaConfirmDecide(i), OTA_CONFIRM_WAIT);
  i.nowMs = 60000 + AR_OTA_CONFIRM_RETRY_MS;
  CHECK_EQ(otaConfirmDecide(i), OTA_CONFIRM_NOW);
}

TEST(a_failed_mark_valid_is_retried_without_wifi_too) {
  OtaConfirmIn i = in(true, false, 0, AR_OTA_CONFIRM_TIMEOUT_MS + 5000);
  i.markFailed = true;
  i.markFailedMs = AR_OTA_CONFIRM_TIMEOUT_MS;
  CHECK_EQ(otaConfirmDecide(i), OTA_CONFIRM_WAIT);
  i.nowMs = AR_OTA_CONFIRM_TIMEOUT_MS + AR_OTA_CONFIRM_RETRY_MS;
  CHECK_EQ(otaConfirmDecide(i), OTA_CONFIRM_NOW);
}

TEST(the_retry_backoff_is_wrap_safe) {
  OtaConfirmIn i = in(true, true, 0, 0xFFFFFF00u);
  i.markFailed = true;
  i.markFailedMs = 0xFFFFFF00u;
  i.nowMs = 0x100u;                               // 512 ms later, across the wrap
  CHECK_EQ(otaConfirmDecide(i), OTA_CONFIRM_WAIT);
}
