// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// logo_policy.h — the decisions in net/logos.cpp that do not need a radio,
// a decoder or a filesystem (security review S9, C4).
//
// v7.2.6 took any HTTP 200 body of 100+ bytes as a logo, ignored drawPng's
// result, and called the slot LOGO_OK either way -- so a truncated or hostile
// PNG became a white (or garbage) chip that was written to /lg/<ICAO> and
// replayed forever. It also wrote one file per airline with no bound.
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

// One FATFS operation per write gap at most (rule 22). With the directory at
// its cap, a pending save first costs an eviction in one gap and the save
// itself in the next; overwriting an existing file needs no room.
enum LogoFsOp : uint8_t { LOGOFS_NONE, LOGOFS_SAVE, LOGOFS_EVICT };
LogoFsOp logoFsNextOp(int fileCount, int cap, bool savePending, bool targetExists);

// /lg/<ICAO> file layout: an 8-byte header, then LOGO_PX^2 RGB565 pixels.
//   'L' 'G' recipe px  crc32(pixels) little-endian
// The recipe covers everything that shapes the pixels (scale, chip colour,
// decoder guard); bump it and every file on every device is refetched
// (rule 24). A header-less v7.2.6 file never matches, because those files
// were written whatever drawPng returned (C4).
static const size_t kLogoHdrBytes = 8;
void logoHdrEncode(uint8_t out[kLogoHdrBytes], uint8_t recipe, uint8_t px, uint32_t pixCrc);
bool logoHdrMatches(const uint8_t hdr[kLogoHdrBytes], uint8_t recipe, uint8_t px,
                    uint32_t pixCrc);
