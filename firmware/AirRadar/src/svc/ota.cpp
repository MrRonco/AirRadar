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
//
// Signing (review S7b). An upload is image || RSA-PSS-SHA256 || zero padding
// to 512 (tools/ota-sign.sh). logic/ota_frame.cpp holds back the last 512
// bytes of the stream, so only image bytes reach Update.write() and the hash;
// at the end the held block is checked against the release key with the
// core's own verifier, and the slot is made bootable only if it passes. The
// core's installSignature() is not used: it needs the size up front, and a
// browser upload of unknown size would hash the signature into the digest.
#include <Arduino.h>
#include <esp_ota_ops.h>
#include <Update.h>
#include <SHA2Builder.h>
#include "ota.h"
#include "ota_pubkey.h"
#include "../core/state.h"
#include "../logic/ota_confirm.h"
#include "../logic/ota_frame.h"

#ifndef UPDATE_SIGN
#error "UPDATE_SIGN is not defined: build_opt.h must sit beside AirRadar.ino"
#endif
static_assert(kOtaSigBytes >= 256 && kOtaSigBytes <= OTA_SIG_BLOCK,
              "release key must be RSA-2048..4096");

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

// ---- signed upload ----------------------------------------------------------
static OtaFrame      s_frame;          // 512-byte holdback: static, not stack
static SHA256Builder s_sha;
static bool          s_upActive = false;
static const char*   s_upErr = "no upload";

static bool emitImage(void*, const uint8_t* p, size_t n) {
  if (Update.write(const_cast<uint8_t*>(p), n) != n) return false;
  s_sha.add(p, n);
  return true;
}

static bool uploadFail(const char* why) {
  if (Update.isRunning()) Update.abort();
  s_upActive = false;
  s_upErr = why;
  Serial.printf("[ota] upload rejected: %s\n", why);
  return false;
}

bool otaUploadBegin() {
  if (Update.isRunning()) Update.abort();
  otaFrameInit(&s_frame);
  s_sha.begin();
  s_upActive = false;
  if (!Update.begin(UPDATE_SIZE_UNKNOWN)) return uploadFail(Update.errorString());
  s_upActive = true;
  s_upErr = "upload incomplete";
  return true;
}

bool otaUploadWrite(const uint8_t* p, size_t n) {
  if (!s_upActive) return false;
  if (!otaFrameFeed(&s_frame, p, n, emitImage, nullptr))
    return uploadFail(Update.hasError() ? Update.errorString() : "flash write failed");
  return true;
}

bool otaUploadEnd() {
  if (!s_upActive) return false;
  const uint8_t* sig = nullptr;
  uint64_t imageLen = 0;
  switch (otaFrameFinish(&s_frame, kOtaSigBytes, &sig, &imageLen)) {
    case OTA_FRAME_OK:          break;
    case OTA_FRAME_TOO_SHORT:   return uploadFail("file too small to be a signed image");
    case OTA_FRAME_BAD_PADDING: return uploadFail("image is not signed (sign it with tools/ota-sign.sh)");
    default:                    return uploadFail("flash write failed");
  }
  s_sha.calculate();
  {
    // Scoped: the verifier owns an mbedTLS context, freed before the commit.
    UpdaterRSAVerifier v(reinterpret_cast<const uint8_t*>(kOtaPubKeyPem), kOtaPubKeyPemLen,
                         HASH_SHA256);
    if (!v.verify(&s_sha, sig, OTA_SIG_BLOCK))
      return uploadFail("signature does not match the release key");
  }
  if (!Update.end(true)) return uploadFail(Update.errorString());
  s_upActive = false;
  s_upErr = "";
  Serial.printf("[ota] signed image verified and installed: %lu bytes\n",
                (unsigned long)imageLen);
  return true;
}

void otaUploadAbort() {
  if (s_upActive || Update.isRunning()) uploadFail("upload aborted");
}

const char* otaUploadError() { return s_upErr; }
