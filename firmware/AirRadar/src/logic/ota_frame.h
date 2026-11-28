// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota_frame.h — split a signed OTA upload into image bytes and signature.
//
// A signed image is image || signature || zeros, the last block exactly
// OTA_SIG_BLOCK bytes (the esp32 core's bin_signing.py format, written by
// tools/ota-sign.sh). The upload arrives in arbitrary chunks and its length
// is not known in advance, so the last OTA_SIG_BLOCK bytes seen are always
// held back: everything before them is certainly image and goes to flash and
// the hash; whatever is held when the upload ends is the signature block.
// The image is therefore written without its signature, verified, and only
// then committed (svc/ota.cpp).
//
// Plain C++17, no Arduino types.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define OTA_SIG_BLOCK   512    // fixed by the core's format (RSA-4096 max)
#define OTA_MIN_IMAGE  4096    // anything smaller is not an ESP32 app image

// Receives bytes that are definitely image, in order. Returns false to abort.
typedef bool (*OtaEmitFn)(void* ctx, const uint8_t* p, size_t n);

struct OtaFrame {
  uint8_t  tail[OTA_SIG_BLOCK];
  size_t   tailLen;
  uint64_t total;       // bytes fed
  bool     failed;      // an emit returned false
};

enum OtaFrameResult {
  OTA_FRAME_OK,
  OTA_FRAME_TOO_SHORT,    // not even a minimal image plus a signature block
  OTA_FRAME_BAD_PADDING,  // bytes after the signature are not zero: unsigned,
                          // truncated, or not this format
  OTA_FRAME_EMIT_FAILED,
};

void otaFrameInit(OtaFrame* f);
bool otaFrameFeed(OtaFrame* f, const uint8_t* p, size_t n, OtaEmitFn emit, void* ctx);
// sigBytes: the key's signature length (384 for RSA-3072). On OK, *sig points
// at the OTA_SIG_BLOCK-byte block inside f and *imageLen is what was emitted.
OtaFrameResult otaFrameFinish(const OtaFrame* f, size_t sigBytes, const uint8_t** sig,
                              uint64_t* imageLen);
