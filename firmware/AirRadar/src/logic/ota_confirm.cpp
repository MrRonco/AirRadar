// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota_confirm.cpp — see ota_confirm.h.
#include "ota_confirm.h"

OtaConfirmAction otaConfirmDecide(const OtaConfirmIn& in) {
  if (!in.pendingVerify) return OTA_CONFIRM_NONE;
  if (in.loopPasses == 0) return OTA_CONFIRM_WAIT;
  if (in.markFailed && (uint32_t)(in.nowMs - in.markFailedMs) < AR_OTA_CONFIRM_RETRY_MS)
    return OTA_CONFIRM_WAIT;
  // Unsigned difference: correct across the 49-day millis() wrap.
  if (in.wifiUp && (uint32_t)(in.nowMs - in.wifiUpSinceMs) >= AR_OTA_CONFIRM_SETTLE_MS)
    return OTA_CONFIRM_NOW;
  // No network at all: millis() counts from boot, so this is time since boot.
  if (!in.wifiUp && in.nowMs >= AR_OTA_CONFIRM_TIMEOUT_MS) return OTA_CONFIRM_NOW;
  return OTA_CONFIRM_WAIT;
}
