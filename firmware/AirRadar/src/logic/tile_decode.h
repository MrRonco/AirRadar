// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tile_decode.h — one JPEG map tile into one slot of the mosaic.
//
// The whole path a tile body takes on the device, in plain C++ so the host
// tests and the fuzz loop run exactly it: logic/jpeg_check first, then the
// vendored, patched TJpgDec (third_party/tjpgd), writing straight into the
// caller's mosaic with every output rectangle bounds-checked. No sprite, no
// LovyanGFX: the decoder's output callback is ours, so a decoder bug cannot
// write outside the slot it was given.
//
// Output pixels are swap565 (RGB565 with the bytes swapped), which is what a
// 16-bit LGFX_Sprite holds, so maptiles' resampler reads a JPEG tile and a
// PNG tile identically.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "jpeg_check.h"

// The decoder's whole working memory. jpeg_check caps a file at four
// quantisers and four Huffman tables, which gives two worst cases, both
// measured by test_tile_fuzz.cpp (tjpgd_pool_worst_case_is_what_the_header_says):
//   colour 4:2:0: 512 B input buffer + 4 quantisers (4 x 256) + the four
//                 standard tables it must carry (1,112) + IDCT and MCU
//                 buffers (576 + 768) = 3,992 B;
//   grey:         512 + 1,024 + one DC and three 162-symbol AC tables
//                 (1,564) + 256 + 384 = 3,740 B.
// A bigger Huffman set cannot come with 4:2:0: colour needs all four slots.
// A smaller pool fails cleanly with JDR_MEM1.
static const size_t kTileJpegPoolBytes = 4096;
// ...and its alignment: the decoder stores int32 quantisers and IDCT
// coefficients in it. heap_caps_malloc and malloc both return more.
static const size_t kTileJpegPoolAlign = 4;

// The largest MCU jpeg_check accepts (4:2:0). A tile edge must be a whole
// number of them.
static const uint16_t kTileMcuPx = 16;

enum TileDecodeResult : uint8_t {
  TDEC_OK = 0,
  TDEC_INVALID,   // jpeg_check refused the body: see *why
  TDEC_DECODE,    // the decoder failed (bad entropy data, pool too small)
  TDEC_BAD_ARGS,  // null buffer, slot or pool; stride < edge; edge not whole MCUs;
                  // pool not kTileJpegPoolAlign-aligned
};

// buf/len: the whole body. edge: the tile's width and height in pixels, a
// non-zero multiple of kTileMcuPx.
// slot: the slot's top-left pixel in the mosaic; stride: mosaic width in
// pixels. pool/poolLen: decoder memory (kTileJpegPoolBytes, aligned to
// kTileJpegPoolAlign). maxLen: the body
// byte cap. why: jpeg_check's verdict, may be null; jdr: the decoder's JRESULT
// on TDEC_DECODE, may be null. On any failure the slot may hold a partial
// image, which the caller discards with the whole mosaic.
TileDecodeResult tileDecodeJpeg(const uint8_t* buf, size_t len, size_t maxLen, uint16_t edge,
                                uint16_t* slot, size_t stride, void* pool, size_t poolLen,
                                JpegCheck* why, int* jdr);

// One decoder output rectangle -- RGB888 in rows, (right-left+1) x
// (bottom-top+1) pixels -- into the slot as swap565, inclusive bounds as
// TJpgDec reports them. jpeg_check has already pinned the frame to
// edge x edge, so every rectangle a correct decoder produces lies inside the
// tile; one that does not is refused, writing nothing, which stops the decode
// instead of writing into a neighbouring tile or past the mosaic. 32-bit
// bounds, as JRECT carries them: nothing is narrowed before the test. Public
// so the tests can drive the check directly.
bool tileWriteRect(uint16_t* slot, size_t stride, uint16_t edge, const uint8_t* rgb,
                   uint32_t left, uint32_t right, uint32_t top, uint32_t bottom);

const char* tileDecodeName(TileDecodeResult r);
