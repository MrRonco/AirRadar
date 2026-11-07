// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota_confirm.h — when a newly installed image has proved itself (review S7a).
//
// The bootloader is built with app rollback, but the Arduino core called
// verifyOta() -- which returns true -- and marked every new image valid
// before setup() ran. An image that booted the runtime and then crashed, hung
// in setup or regressed into a reset loop could never roll back. svc/ota.cpp
// now defers that (verifyRollbackLater) and asks this function, once per loop
// pass, whether the image has done enough: one full loop pass with the
// display up, then either Wi-Fi up for a settle period or, for a unit with no
// network, a timeout. A reset before then boots the previous image. If the
// mark itself fails (a flash write error), the image is still pending and is
// asked about again after AR_OTA_CONFIRM_RETRY_MS (review R2-S9).
//
// Plain C++17, no Arduino types.
#pragma once
#include <stdint.h>
#include "../config.h"

struct OtaConfirmIn {
  bool     pendingVerify;  // running image is ESP_OTA_IMG_PENDING_VERIFY
  uint32_t loopPasses;     // completed loop() passes (setup, display done)
  bool     wifiUp;
  uint32_t wifiUpSinceMs;  // millis() when Wi-Fi last came up
  uint32_t nowMs;
  bool     markFailed;     // the last mark-valid attempt failed (review R2-S9)
  uint32_t markFailedMs;   // ...at this millis()
};

enum OtaConfirmAction { OTA_CONFIRM_NONE, OTA_CONFIRM_WAIT, OTA_CONFIRM_NOW };

OtaConfirmAction otaConfirmDecide(const OtaConfirmIn& in);
