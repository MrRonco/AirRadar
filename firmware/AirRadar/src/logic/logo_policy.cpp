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
