// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota.cpp — see ota.h.
//
// Rollback (review S7a). The prebuilt bootloader has app rollback enabled, so
// a freshly installed image boots in ESP_OTA_IMG_PENDING_VERIFY and a reset
// before it is marked valid boots the previous image instead. The Arduino
// core then threw that away: initArduino() calls verifyOta(), which returns
// true, and marks the image valid before setup() has run a line. Overriding
// verifyRollbackLater() takes the decision back, and logic/ota_confirm.cpp
// makes it -- after the display is up, one full loop pass, and either Wi-Fi
// settled or a timeout for a unit with no network.
#include <Arduino.h>
#include <esp_ota_ops.h>
#include "ota.h"
#include "../core/state.h"
#include "../logic/ota_confirm.h"

// The core's weak hook (esp32-hal-misc.c, C linkage). true = "I will verify".
extern "C" bool verifyRollbackLater() { return true; }

static bool     s_pending = false;
static uint32_t s_passes = 0;
static bool     s_wifiWasUp = false;
static uint32_t s_wifiSince = 0;

static bool runningImagePendingVerify() {
  const esp_partition_t* p = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  return p && esp_ota_get_state_partition(p, &st) == ESP_OK &&
         st == ESP_OTA_IMG_PENDING_VERIFY;
}

void otaBootCheck() {
  s_pending = runningImagePendingVerify();
  if (s_pending)
    Serial.println("[ota] new image on probation: a reset before it is confirmed "
                   "boots the previous one");
}

void otaRollbackNow(const char* why) {
  if (!s_pending) return;
  Serial.printf("[ota] %s - rolling back to the previous image\n", why);
  esp_ota_mark_app_invalid_rollback_and_reboot();   // returns only on failure
  Serial.println("[ota] rollback failed: no previous image to return to");
}

void otaLoop(uint32_t nowMs) {
  if (!s_pending) return;
  s_passes++;
  if (g_wifiUp && !s_wifiWasUp) s_wifiSince = nowMs;
  s_wifiWasUp = g_wifiUp;
  const OtaConfirmIn in = {true, s_passes, g_wifiUp, s_wifiSince, nowMs};
  if (otaConfirmDecide(in) != OTA_CONFIRM_NOW) return;
  const esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
  Serial.printf("[ota] image confirmed after %lu s (%s)%s\n", (unsigned long)(nowMs / 1000),
                g_wifiUp ? "Wi-Fi up" : "no Wi-Fi, timeout",
                e == ESP_OK ? "" : " - mark_valid FAILED");
  s_pending = false;
}
