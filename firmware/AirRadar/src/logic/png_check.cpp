// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// png_check.cpp — see png_check.h.
#include "png_check.h"
#include <string.h>
#include "crc32.h"

static const uint8_t  kSig[8]       = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
static const size_t   kSigLen       = sizeof(kSig);
static const size_t   kChunkOverhead = 12;           // length + type + CRC
static const uint32_t kIhdrLen      = 13;
static const size_t   kMinLen       = kSigLen + kChunkOverhead + kIhdrLen + kChunkOverhead;
static const uint32_t kPngDimMax    = 0x7FFFFFFFu;    // PNG spec: 2^31 - 1
// lgfx_pngle sizes its scanline buffer as stride + 2 * bytes-per-pixel in a
// 32-bit size_t on the ESP32. Anything that does not fit a signed 32-bit int
// is either a wrap or an allocation no ESP32 could make.
static const uint64_t kStrideMax    = 0x7FFFFFFFull;

static uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static bool isTypeChar(uint8_t c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

// Channels for a colour type, or 0 when the type does not exist.
static int channelsFor(uint8_t ct) {
  switch (ct) {
    case 0: return 1;   // grey
    case 2: return 3;   // RGB
    case 3: return 1;   // palette index
    case 4: return 2;   // grey + alpha
    case 6: return 4;   // RGBA
    default: return 0;
  }
}

// PNG spec table 11.1: the bit depths each colour type may use.
static bool depthAllowed(uint8_t ct, uint8_t depth) {
  switch (ct) {
    case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
    case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
    case 2:
    case 4:
    case 6: return depth == 8 || depth == 16;
    default: return false;
  }
}

static PngCheck checkIhdr(const uint8_t* d, uint32_t maxW, uint32_t maxH, PngInfo* out) {
  const uint32_t w = be32(d), h = be32(d + 4);
  const uint8_t depth = d[8], ct = d[9], comp = d[10], filt = d[11], il = d[12];
  if (w == 0 || h == 0 || w > kPngDimMax || h > kPngDimMax || w > maxW || h > maxH)
    return PNG_BAD_DIMS;
  if (!depthAllowed(ct, depth) || comp != 0 || filt != 0 || il > 1) return PNG_BAD_FORMAT;
  // The decoder's own arithmetic, done in 64 bits: if this does not fit, the
  // 32-bit version on the device has wrapped.
  const uint64_t bits   = (uint64_t)w * (uint64_t)channelsFor(ct) * depth;
  const uint64_t stride = (bits + 7) >> 3;
  const uint64_t bpp    = ((uint64_t)channelsFor(ct) * depth + 7) >> 3;
  if (stride + 2 * bpp > kStrideMax) return PNG_BAD_STRIDE;
  if (out) {
    out->width = w; out->height = h;
    out->depth = depth; out->colorType = ct; out->interlace = il;
  }
  return PNG_OK;
}

PngCheck pngCheck(const uint8_t* buf, size_t len, uint32_t maxW, uint32_t maxH,
                  PngInfo* out) {
  if (!buf || len < kMinLen) return PNG_TOO_SHORT;
  if (memcmp(buf, kSig, kSigLen) != 0) return PNG_BAD_SIG;

  size_t pos = kSigLen;
  bool first = true;
  while (len - pos >= kChunkOverhead) {
    const uint32_t clen = be32(buf + pos);
    const uint8_t* type = buf + pos + 4;
    // Compare against what is left rather than adding to pos, so a hostile
    // 0xFFFFFFFF length cannot wrap the sum.
    if (clen > len - pos - kChunkOverhead) return PNG_TRUNCATED;
    const uint8_t* data = type + 4;
    const bool isIhdr = memcmp(type, "IHDR", 4) == 0;
    if (first) {
      if (!isIhdr || clen != kIhdrLen) return PNG_NO_IHDR;
    } else if (isIhdr) {
      return PNG_BAD_CHUNK;                 // the decoder only honours the first
    }
    for (int i = 0; i < 4; i++)
      if (!isTypeChar(type[i])) return PNG_BAD_CHUNK;
    if (crc32Update(0, type, 4 + (size_t)clen) != be32(data + clen)) return PNG_BAD_CHUNK;
    if (first) {
      const PngCheck r = checkIhdr(data, maxW, maxH, out);
      if (r != PNG_OK) return r;
      first = false;
    }
    if (memcmp(type, "IEND", 4) == 0) return clen == 0 ? PNG_OK : PNG_BAD_CHUNK;
    pos += kChunkOverhead + clen;
  }
  return PNG_TRUNCATED;                     // ran out of bytes before IEND
}

const char* pngCheckName(PngCheck r) {
  switch (r) {
    case PNG_OK:         return "ok";
    case PNG_TOO_SHORT:  return "too-short";
    case PNG_BAD_SIG:    return "bad-signature";
    case PNG_NO_IHDR:    return "no-ihdr";
    case PNG_BAD_DIMS:   return "bad-dims";
    case PNG_BAD_FORMAT: return "bad-format";
    case PNG_BAD_STRIDE: return "bad-stride";
    case PNG_BAD_CHUNK:  return "bad-chunk";
    case PNG_TRUNCATED:  return "truncated";
  }
  return "?";
}
