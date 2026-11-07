// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota.h — OTA image lifecycle: the signed upload path /update streams into,
// and rollback confirmation of whatever it installed. Loop context only.
#pragma once
#include <stddef.h>
#include <stdint.h>

void otaBootCheck();                 // setup(), first thing: is this a new image?
void otaRollbackNow(const char* why);  // setup failed: boot the previous image
void otaLoop(uint32_t nowMs);        // end of every loop() pass: confirm when due

// Signed upload (review S7b). Begin, write every received chunk, then End:
// End commits the image only if its trailing block is a valid signature by
// the release key (svc/ota_pubkey.h). Any false return leaves the running
// image and the boot partition untouched; otaUploadError() says why.
bool otaUploadBegin();
bool otaUploadWrite(const uint8_t* p, size_t n);
bool otaUploadEnd();
void otaUploadAbort();
const char* otaUploadError();
