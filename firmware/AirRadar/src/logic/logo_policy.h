// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logo_policy.h — the decisions in net/logos.cpp that do not need a radio
// or a decoder (security review S9, C4).
//
// v7.2.6 took any HTTP 200 body of 100+ bytes as a logo, ignored drawPng's
// result, and called the slot LOGO_OK either way -- so a truncated or hostile
// PNG became a white (or garbage) chip that was written to /lg/<ICAO> and
// replayed forever. v7.3.0 keeps logos in RAM only (rule 22), so a bad chip
// now lasts one boot at most, but it is still never made.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "png_check.h"

// What one download was.
enum LogoVerdict : uint8_t {
  LOGOV_OK,          // a complete, valid PNG: decode it
  LOGOV_MISS,        // 404: the pack has no logo for this airline (an answer)
  LOGOV_TRANSIENT,   // transport: timeout, short read, 5xx -- retry soon
  LOGOV_BAD,         // the server sent something that is not a usable logo
};

// httpCode: HTTP status, or negative for a transport failure.
// contentLength: the header, or -1 if absent. got: bytes read; cap: buffer.
// pc: pngCheck() of those bytes (ignored unless the transfer was whole).
LogoVerdict logoBodyVerdict(int httpCode, int contentLength, size_t got, size_t cap,
                            PngCheck pc);
