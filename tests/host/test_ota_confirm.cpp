// Host tests for logic/ota_confirm: when a freshly installed image is marked
// valid (review S7a). The Arduino core marked every image valid before
// setup() ran, so the bootloader's rollback could never fire.
#include "minitest.h"
#include "logic/ota_confirm.h"

static OtaConfirmIn in(bool pending, bool wifi, uint32_t wifiSince, uint32_t now,
                       uint32_t passes = 1) {
  OtaConfirmIn i = {pending, passes, wifi, wifiSince, now};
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
