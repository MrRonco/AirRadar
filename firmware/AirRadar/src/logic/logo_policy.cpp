// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logo_policy.cpp — see logo_policy.h.
#include "logo_policy.h"

LogoVerdict logoBodyVerdict(int code, int clen, size_t got, size_t cap, PngCheck pc) {
  if (code == 404) return LOGOV_MISS;
  if (code != 200) return LOGOV_TRANSIENT;          // incl. negative: transport
  // Announced bigger than any logo we accept: not a logo, and not worth
  // downloading again in five seconds.
  if (clen >= 0 && (size_t)clen >= cap) return LOGOV_BAD;
  if (clen >= 0) {
    if (got < (size_t)clen) return LOGOV_TRANSIENT;  // connection cut short
    if (got > (size_t)clen) return LOGOV_BAD;
  } else if (got >= cap) {
    return LOGOV_BAD;                                // filled the buffer: too big
  }
  // Whole as far as the transport can tell. Without a Content-Length a cut
  // transfer and a truncated file look the same, so a PNG that does not end
  // in IEND is treated as bad content (backed off), not retried in 5 s.
  return pc == PNG_OK ? LOGOV_OK : LOGOV_BAD;
}

LogoFsOp logoFsNextOp(int count, int cap, bool pending, bool targetExists) {
  if (!pending || cap <= 0) return LOGOFS_NONE;
  if (targetExists || count < cap) return LOGOFS_SAVE;
  return LOGOFS_EVICT;
}

static void putLe32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

void logoHdrEncode(uint8_t out[kLogoHdrBytes], uint8_t recipe, uint8_t px, uint32_t pixCrc) {
  out[0] = 'L';
  out[1] = 'G';
  out[2] = recipe;
  out[3] = px;
  putLe32(out + 4, pixCrc);
}

bool logoHdrMatches(const uint8_t hdr[kLogoHdrBytes], uint8_t recipe, uint8_t px,
                    uint32_t pixCrc) {
  uint8_t want[kLogoHdrBytes];
  logoHdrEncode(want, recipe, px, pixCrc);
  for (size_t i = 0; i < kLogoHdrBytes; i++)
    if (hdr[i] != want[i]) return false;
  return true;
}
