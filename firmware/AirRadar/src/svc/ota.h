// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota.h — OTA image lifecycle: rollback confirmation (and, with signing, the
// verified upload path used by /update). Loop context only.
#pragma once
#include <stdint.h>

void otaBootCheck();                 // setup(), first thing: is this a new image?
void otaRollbackNow(const char* why);  // setup failed: boot the previous image
void otaLoop(uint32_t nowMs);        // end of every loop() pass: confirm when due
