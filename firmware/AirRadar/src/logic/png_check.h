// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// png_check.h — structural PNG validation BEFORE LovyanGFX's decoder runs.
//
// Why: lgfx_pngle computes the scanline stride in 32 bits. An IHDR width of
// 0x40000001 (RGBA8) wraps it to a 12-byte buffer while the draw loop still
// walks ~1e9 pixels -- a 68-byte PNG is an out-of-bounds heap read on the
// ESP32 (security review S2). We may not patch the library, so every body
// that reaches drawPng() must pass this check first: map tiles from the CDN
// and airline logos from the third-party pack alike.
//
// What it proves, in one pass over a body that is already fully in RAM:
//   * the 8-byte signature, and IHDR as the first chunk with length 13
//     (pngle reads the header from a FIXED offset, so this matters);
//   * width/height within the caller's bounds, and a legal PNG format
//     (bit depth x colour type, compression 0, filter 0, interlace 0/1);
//   * the row stride computed in 64 bits fits the decoder's arithmetic;
//   * every chunk length stays inside the buffer, every CRC matches, there
//     is exactly one IHDR, and the stream ends in IEND -- so a truncated
//     body (short read, chunked transfer leftovers, an HTML error page) is
//     rejected here rather than decoded into a blank image and cached.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum PngCheck : uint8_t {
  PNG_OK = 0,
  PNG_TOO_SHORT,     // shorter than signature + IHDR + IEND
  PNG_BAD_SIG,
  PNG_NO_IHDR,       // first chunk is not a 13-byte IHDR
  PNG_BAD_DIMS,      // zero, or above the caller's bounds
  PNG_BAD_FORMAT,    // depth/colour type/compression/filter/interlace
  PNG_BAD_STRIDE,    // 64-bit stride too large for the decoder
  PNG_BAD_CHUNK,     // bad chunk type, duplicate IHDR, CRC mismatch
  PNG_TRUNCATED,     // a chunk runs past the end, or no IEND
};

struct PngInfo {
  uint32_t width, height;
  uint8_t  depth, colorType, interlace;
};

// out may be null. Never reads outside buf[0..len).
PngCheck pngCheck(const uint8_t* buf, size_t len, uint32_t maxW, uint32_t maxH,
                  PngInfo* out);

// Short stable name for logs ("ok", "bad-dims", ...).
const char* pngCheckName(PngCheck r);
