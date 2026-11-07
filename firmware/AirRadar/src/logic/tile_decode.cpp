// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_decode.cpp — see tile_decode.h.
#include "tile_decode.h"
#include <string.h>
#include "../third_party/tjpgd/ar_tjpgd.h"

namespace {
struct Ctx {
  const uint8_t* buf;
  size_t         len, pos;
  uint16_t*      slot;
  size_t         stride;
  uint32_t       edge;
};

// The decoder's input: bytes from the body, or a skip when out is null.
uint32_t tileIn(void* dev, uint8_t* out, uint32_t n) {
  Ctx* c = (Ctx*)dev;
  const size_t left = c->len - c->pos;
  const size_t k = n < left ? n : left;
  if (out) memcpy(out, c->buf + c->pos, k);
  c->pos += k;
  return (uint32_t)k;
}

// One decoded MCU, RGB888 in rows, into the slot as swap565. jpeg_check has
// already pinned the frame to edge x edge, so every rectangle lies inside the
// tile; a decoder bug that produced one outside it stops the decode (0 ->
// JDR_INTR) instead of writing into a neighbouring tile or past the mosaic.
uint32_t tileOut(void* dev, void* bitmap, JRECT* r) {
  const Ctx* c = (const Ctx*)dev;
  if (r->left > r->right || r->top > r->bottom || r->right >= c->edge || r->bottom >= c->edge)
    return 0;
  const uint8_t* p = (const uint8_t*)bitmap;
  for (uint32_t y = r->top; y <= r->bottom; y++) {
    uint16_t* row = c->slot + (size_t)y * c->stride;
    for (uint32_t x = r->left; x <= r->right; x++, p += 3) {
      const uint16_t v = (uint16_t)(((p[0] & 0xF8) << 8) | ((p[1] & 0xFC) << 3) | (p[2] >> 3));
      row[x] = (uint16_t)((v >> 8) | (v << 8));
    }
  }
  return 1;
}
}  // namespace

TileDecodeResult tileDecodeJpeg(const uint8_t* buf, size_t len, size_t maxLen, uint16_t edge,
                                uint16_t* slot, size_t stride, void* pool, size_t poolLen,
                                JpegCheck* why, int* jdr) {
  // edge: whole 16 px MCUs only, so the decoder never takes its partial-MCU
  // squeeze (ar_tjpgd.c patch 9) -- a path the device has no use for.
  // pool: word-aligned, because the decoder carves int32 and uint16 tables
  // out of it at multiples of 4 from its start.
  if (!buf || !slot || !pool || stride < edge || edge == 0 || edge % kTileMcuPx ||
      (uintptr_t)pool % kTileJpegPoolAlign)
    return TDEC_BAD_ARGS;
  const JpegCheck chk = jpegCheck(buf, len, edge, edge, maxLen, nullptr);
  if (why) *why = chk;
  if (chk != JPG_OK) return TDEC_INVALID;
  arJdec jd;
  memset(&jd, 0, sizeof(jd));
  Ctx ctx = {buf, len, 0, slot, stride, edge};
  // The decoder keeps the pool size in a uint16_t.
  const uint_fast16_t sz = (uint_fast16_t)(poolLen > 0xFFFF ? 0xFFFF : poolLen);
  JRESULT r = ar_jd_prepare(&jd, tileIn, pool, sz, &ctx);
  if (r == JDR_OK) r = ar_jd_decomp(&jd, tileOut, 0);
  if (r == JDR_OK) return TDEC_OK;
  if (jdr) *jdr = (int)r;
  return TDEC_DECODE;
}

const char* tileDecodeName(TileDecodeResult r) {
  switch (r) {
    case TDEC_OK:       return "ok";
    case TDEC_INVALID:  return "invalid";
    case TDEC_DECODE:   return "decode-error";
    case TDEC_BAD_ARGS: return "bad-args";
  }
  return "?";
}
