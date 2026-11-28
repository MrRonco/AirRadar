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
#include "../logic/ota_upload.h"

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
static bool     s_markFailed = false;
static uint32_t s_markFailedMs = 0;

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
  const OtaConfirmIn in = {true,     s_passes,     g_wifiUp, s_wifiSince,
                           nowMs,    s_markFailed, s_markFailedMs};
  if (otaConfirmDecide(in) != OTA_CONFIRM_NOW) return;
  const esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
  if (e != ESP_OK) {
    // Still PENDING_VERIFY in otadata: forgetting it here would roll a good
    // image back on its next reboot (review R2-S9). Ask again later.
    Serial.printf("[ota] mark_valid FAILED (%s) - retrying in %lu s\n", esp_err_to_name(e),
                  (unsigned long)(AR_OTA_CONFIRM_RETRY_MS / 1000));
    s_markFailed = true;
    s_markFailedMs = nowMs;
    return;
  }
  Serial.printf("[ota] image confirmed after %lu s (%s)\n", (unsigned long)(nowMs / 1000),
                g_wifiUp ? "Wi-Fi up" : "no Wi-Fi, timeout");
  s_pending = false;
  s_markFailed = false;
}

// ---- signed upload ----------------------------------------------------------
// The transaction logic is logic/ota_upload.cpp; these are its hands.
static OtaReq        s_req;            // holds the 512-byte holdback: static, not stack
static SHA256Builder s_sha;

static bool opBegin(void*) {
  if (Update.isRunning()) Update.abort();
  s_sha.begin();
  return Update.begin(UPDATE_SIZE_UNKNOWN);
}

static bool opWrite(void*, const uint8_t* p, size_t n) {
  if (Update.write(const_cast<uint8_t*>(p), n) != n) return false;
  s_sha.add(p, n);
  return true;
}

static bool opVerify(void*, const uint8_t* sig, size_t n) {
  s_sha.calculate();
  // Scoped: the verifier owns an mbedTLS context, freed before any commit.
  UpdaterRSAVerifier v(reinterpret_cast<const uint8_t*>(kOtaPubKeyPem), kOtaPubKeyPemLen,
                       HASH_SHA256);
  return v.verify(&s_sha, sig, n);
}

static bool opCommit(void*) { return Update.end(true); }   // esp_ota_set_boot_partition

static void opAbort(void*) {
  if (Update.isRunning()) Update.abort();
}

// R3-S2: no update while this image is on probation. s_pending stays set
// until mark-valid succeeds, so a failed mark (R2-S9) keeps refusing too.
static bool opAllowed(void*) { return !s_pending; }

static const OtaUploadOps kOps = {nullptr, opBegin, opWrite, opVerify, opCommit, opAbort, opAllowed};

bool otaUploadAllowed() { return !s_pending; }

bool otaUploadPartStart(uint32_t serial) {
  const bool ok = otaReqPartStart(&s_req, serial, kOps);
  if (!ok && s_req.probation)
    Serial.println("[ota] upload refused: previous image not yet confirmed");
  else if (!ok)
    Serial.printf("[ota] second file part refused: %s\n", s_req.err);
  return ok;
}

void otaUploadPartWrite(uint32_t serial, const uint8_t* p, size_t n) {
  otaReqPartWrite(&s_req, serial, p, n, kOps);
}

void otaUploadPartEnd(uint32_t serial) {
  otaReqPartEnd(&s_req, serial, kOtaSigBytes, kOps);
  if (s_req.st == OTA_REQ_VERIFIED)
    Serial.println("[ota] signature verified; installing once the request completes");
}

void otaUploadPartAborted(uint32_t serial) { otaReqPartAborted(&s_req, serial, kOps); }

OtaReqResult otaUploadFinish(uint32_t serial) {
  const OtaReqResult r = otaReqFinish(&s_req, serial, kOps);
  if (r == OTA_REQ_COMMITTED) Serial.println("[ota] signed image installed");
  else if (r == OTA_REQ_REJECTED) Serial.printf("[ota] upload rejected: %s\n", otaUploadError());
  return r;
}

const char* otaUploadError() {
  if (s_req.err) return s_req.err;
  return Update.hasError() ? Update.errorString() : "unknown error";
}
