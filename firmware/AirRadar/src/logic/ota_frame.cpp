// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ota_frame.cpp — see ota_frame.h.
#include "ota_frame.h"
#include <string.h>

void otaFrameInit(OtaFrame* f) { memset(f, 0, sizeof(*f)); }

bool otaFrameFeed(OtaFrame* f, const uint8_t* p, size_t n, OtaEmitFn emit, void* ctx) {
  if (f->failed) return false;
  if (!n) return true;
  f->total += n;
  if (f->tailLen + n <= OTA_SIG_BLOCK) {             // still inside the holdback
    memcpy(f->tail + f->tailLen, p, n);
    f->tailLen += n;
    return true;
  }
  // `over` bytes are now certainly image: the oldest held bytes first, then
  // the front of p. The last OTA_SIG_BLOCK bytes stay held.
  const size_t over = f->tailLen + n - OTA_SIG_BLOCK;
  const size_t fromTail = over < f->tailLen ? over : f->tailLen;
  if (fromTail && !emit(ctx, f->tail, fromTail)) { f->failed = true; return false; }
  memmove(f->tail, f->tail + fromTail, f->tailLen - fromTail);
  f->tailLen -= fromTail;
  const size_t fromP = over - fromTail;
  if (fromP && !emit(ctx, p, fromP)) { f->failed = true; return false; }
  memcpy(f->tail + f->tailLen, p + fromP, n - fromP);
  f->tailLen += n - fromP;
  return true;
}

OtaFrameResult otaFrameFinish(const OtaFrame* f, size_t sigBytes, const uint8_t** sig,
                              uint64_t* imageLen) {
  *sig = nullptr;
  *imageLen = 0;
  if (f->failed) return OTA_FRAME_EMIT_FAILED;
  if (f->total < (uint64_t)OTA_MIN_IMAGE + OTA_SIG_BLOCK || f->tailLen != OTA_SIG_BLOCK)
    return OTA_FRAME_TOO_SHORT;
  if (sigBytes == 0 || sigBytes > OTA_SIG_BLOCK) return OTA_FRAME_BAD_PADDING;
  for (size_t i = sigBytes; i < OTA_SIG_BLOCK; i++)
    if (f->tail[i]) return OTA_FRAME_BAD_PADDING;
  *sig = f->tail;
  *imageLen = f->total - OTA_SIG_BLOCK;
  return OTA_FRAME_OK;
}
