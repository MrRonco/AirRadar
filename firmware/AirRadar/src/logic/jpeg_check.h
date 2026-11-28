// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// jpeg_check.h — structural JPEG validation BEFORE the tile decoder runs.
//
// Why: base-map tiles are JPEG since v7.3.0 (Esri World Dark Gray Base), and
// they arrive over TLS that verifies no certificate (setInsecure, like every
// other fetch on this device), so a tile body is attacker-controlled input.
// The decoder (third_party/tjpgd, ChaN's TJpgDec as LovyanGFX ships it) was
// written for trusted files: it loops on a DQT length that is not a multiple
// of 65, walks past a DHT segment whose counts overrun it, and shifts by an
// unchecked bit count for an out-of-range Huffman symbol. This walk accepts
// only what a 256x256 map tile actually is, so the decoder never sees any of
// that. It is the same contract as logic/png_check for the PNG decoder.
//
// What it proves, in one pass over a body that is already fully in RAM, never
// reading outside buf[0..len):
//   * SOI first, then only APPn, COM, DQT, DHT, DRI and one SOF0 before the
//     single SOS -- no fill bytes, no progressive, extended, lossless or
//     arithmetic frame, no DAC, no unknown marker;
//   * every segment length inside the buffer and exactly the size its
//     content says (DQT a whole number of 8-bit tables, DHT tables whose
//     counts add up, form a valid prefix code and hold only baseline symbols);
//   * SOF0 is 8-bit, exactly the caller's width x height, 1 or 3 components,
//     with the sampling the decoder implements (Y 1x1, 2x1 or 2x2, chroma 1x1;
//     grey 1x1) and quantiser ids that a DQT defined;
//   * SOS names every component once, in frame order, with the table pairs the
//     decoder uses (0/0 for Y, 1/1 for chroma), all defined, Ss=0 Se=63 A=0;
//   * the entropy data contains only stuffed 0xFF00 and, when DRI set one,
//     RST0-7 -- and ends in EOI at exactly the last two bytes, so a truncated
//     body (short read, chunked leftovers, an HTML error page) fails here.
// What it CANNOT prove is that the Huffman-coded data is well formed: that is
// only known by decoding it, and the decoder's own patches cover it (an AC run
// past coefficient 63 is the one that matters -- see third_party/tjpgd).
#pragma once
#include <stddef.h>
#include <stdint.h>

enum JpegCheck : uint8_t {
  JPG_OK = 0,
  JPG_TOO_SHORT,     // null, or shorter than any possible tile
  JPG_TOO_BIG,       // longer than the caller's byte cap
  JPG_BAD_SOI,
  JPG_BAD_MARKER,    // fill bytes, a marker not allowed where it stands
  JPG_UNSUPPORTED,   // SOF1-15 (progressive, extended, lossless, arithmetic), DAC
  JPG_BAD_SEGMENT,   // length field too small, or not the size its content needs
  JPG_BAD_DIMS,
  JPG_BAD_FORMAT,    // precision, component count, sampling, quantiser id
  JPG_BAD_TABLE,     // DQT/DHT content, or more tables than a tile needs
  JPG_BAD_SCAN,      // SOS header, or a table it needs was never defined
  JPG_TRUNCATED,     // a segment or the entropy data runs off the end
  JPG_TRAILING,      // bytes after EOI
};

struct JpegInfo {
  uint16_t width, height;
  uint8_t  comps;        // 1 or 3
  uint8_t  ySampling;    // 0x11, 0x21 or 0x22
  uint16_t restart;      // DRI interval in MCUs, 0 = none
};

// out may be null. width/height: the exact frame size the caller will accept.
// maxLen: the byte cap for the whole body.
JpegCheck jpegCheck(const uint8_t* buf, size_t len, uint16_t width, uint16_t height,
                    size_t maxLen, JpegInfo* out);

// Short stable name for logs ("ok", "bad-dims", ...).
const char* jpegCheckName(JpegCheck r);
