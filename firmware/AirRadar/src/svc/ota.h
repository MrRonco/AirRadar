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

// Signed upload (reviews S7b, R2-S1). One /update request is one
// transaction, identified by the web server's request serial: PartStart,
// PartWrite*, PartEnd for its single file part (a second part is refused and
// poisons the request), then Finish from the done handler -- the only place
// that commits, i.e. selects the new boot partition. Anything but a single
// verified part leaves the running image and otadata untouched.
#include "../logic/ota_upload.h"
// False while the running image is on rollback probation (review R3-S2):
// /update answers 409 until it is confirmed.
bool         otaUploadAllowed();
bool         otaUploadPartStart(uint32_t serial);   // false: refused, close the socket
void         otaUploadPartWrite(uint32_t serial, const uint8_t* p, size_t n);
void         otaUploadPartEnd(uint32_t serial);
void         otaUploadPartAborted(uint32_t serial);
OtaReqResult otaUploadFinish(uint32_t serial);
const char*  otaUploadError();
