// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// jpeg_check.cpp — see jpeg_check.h.
#include "jpeg_check.h"

// TJpgDec copies every segment it interprets into one 512-byte input buffer
// (JD_SZBUF) and fails a bigger one -- refuse it here with a name instead.
static const size_t   kDecoderSegMax = 512;
// A tile needs two quantisers and four Huffman tables. The cap bounds the
// decoder's memory pool, which every repeated table draws from again.
static const int      kMaxQtTables   = 4;
static const int      kMaxHuffTables = 4;
static const uint32_t kQtTableBytes  = 65;          // Pq/Tq + 64 8-bit values
static const uint32_t kHuffHeadBytes = 17;          // Tc/Th + 16 counts
// Baseline symbol limits (T.81 F.1.2): DC categories 0-11; AC sizes 1-10,
// plus EOB (0x00) and ZRL (0xF0). At most 162 AC symbols exist.
static const uint8_t  kDcMaxSymbol   = 11;
static const uint8_t  kAcMaxSize     = 10;
static const uint32_t kDcMaxCount    = 12;
static const uint32_t kAcMaxCount    = 162;

namespace {
struct Walk {
  bool     haveSof;
  uint16_t width, height;
  uint8_t  comps;
  uint8_t  ids[3], samp[3], tq[3];
  bool     qt[4];
  bool     huff[2][2];   // [class 0 DC / 1 AC][table id]
  int      qtCount, huffCount;
  uint16_t restart;
};

uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }

JpegCheck walkDqt(Walk& w, const uint8_t* d, size_t n) {
  if (n == 0 || n % kQtTableBytes) return JPG_BAD_SEGMENT;
  for (size_t p = 0; p < n; p += kQtTableBytes) {
    const uint8_t pq = d[p] >> 4, tq = d[p] & 0x0F;
    if (pq != 0 || tq > 3 || ++w.qtCount > kMaxQtTables) return JPG_BAD_TABLE;
    w.qt[tq] = true;
  }
  return JPG_OK;
}

// One Huffman table's counts: a non-empty prefix code that fits its lengths.
bool huffCountsValid(const uint8_t counts[16], uint32_t maxSymbols, uint32_t* total) {
  uint32_t code = 0, sum = 0;
  for (uint32_t len = 1; len <= 16; len++) {
    code += counts[len - 1];
    sum += counts[len - 1];
    if (code > (1u << len)) return false;   // more codes than this length has
    code <<= 1;
  }
  *total = sum;
  return sum >= 1 && sum <= maxSymbols;
}

bool huffSymbolsValid(const uint8_t* sym, uint32_t n, bool ac) {
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t s = sym[i];
    if (!ac) {
      if (s > kDcMaxSymbol) return false;
    } else if ((s & 0x0F) == 0) {
      if (s != 0x00 && s != 0xF0) return false;   // only EOB and ZRL carry no bits
    } else if ((s & 0x0F) > kAcMaxSize) {
      return false;
    }
  }
  return true;
}

JpegCheck walkDht(Walk& w, const uint8_t* d, size_t n) {
  if (n == 0) return JPG_BAD_SEGMENT;
  size_t p = 0;
  while (p < n) {
    if (n - p < kHuffHeadBytes) return JPG_BAD_SEGMENT;
    const uint8_t tc = d[p] >> 4, th = d[p] & 0x0F;
    if (tc > 1 || th > 1 || ++w.huffCount > kMaxHuffTables) return JPG_BAD_TABLE;
    uint32_t np = 0;
    if (!huffCountsValid(d + p + 1, tc ? kAcMaxCount : kDcMaxCount, &np))
      return JPG_BAD_TABLE;
    if (n - p - kHuffHeadBytes < np) return JPG_BAD_SEGMENT;
    if (!huffSymbolsValid(d + p + kHuffHeadBytes, np, tc == 1)) return JPG_BAD_TABLE;
    w.huff[tc][th] = true;
    p += kHuffHeadBytes + np;
  }
  return JPG_OK;
}

bool samplingValid(uint8_t comps, int i, uint8_t s) {
  if (i > 0 || comps == 1) return s == 0x11;
  return s == 0x11 || s == 0x21 || s == 0x22;     // what TJpgDec implements
}

JpegCheck walkSof(Walk& w, const uint8_t* d, size_t n, uint16_t width, uint16_t height) {
  if (w.haveSof) return JPG_BAD_FORMAT;           // the decoder keeps the last
  if (n < 6 || n != 6 + 3 * (size_t)d[5]) return JPG_BAD_SEGMENT;
  if (d[0] != 8) return JPG_BAD_FORMAT;
  const uint8_t nc = d[5];
  if (nc != 1 && nc != 3) return JPG_BAD_FORMAT;
  if (be16(d + 1) != height || be16(d + 3) != width) return JPG_BAD_DIMS;
  for (int i = 0; i < nc; i++) {
    const uint8_t* c = d + 6 + 3 * i;
    if (!samplingValid(nc, i, c[1]) || c[2] > 3) return JPG_BAD_FORMAT;
    for (int j = 0; j < i; j++)
      if (w.ids[j] == c[0]) return JPG_BAD_FORMAT;
    w.ids[i] = c[0];
    w.samp[i] = c[1];
    w.tq[i] = c[2];
  }
  w.haveSof = true;
  w.width = width;
  w.height = height;
  w.comps = nc;
  return JPG_OK;
}

// The SOS header: every frame component once, in order, with the tables the
// decoder will actually use for it (it picks DC/AC table 0 for Y and 1 for
// chroma whatever the header says, so any other choice would be misread).
JpegCheck walkSos(const Walk& w, const uint8_t* d, size_t n) {
  if (!w.haveSof) return JPG_BAD_SCAN;
  if (n < 1 || n != 4 + 2 * (size_t)d[0]) return JPG_BAD_SEGMENT;
  if (d[0] != w.comps) return JPG_BAD_SCAN;
  for (int i = 0; i < w.comps; i++) {
    const uint8_t tables = i == 0 ? 0x00 : 0x11, id = i == 0 ? 0 : 1;
    if (d[1 + 2 * i] != w.ids[i] || d[2 + 2 * i] != tables) return JPG_BAD_SCAN;
    if (!w.huff[0][id] || !w.huff[1][id] || !w.qt[w.tq[i]]) return JPG_BAD_SCAN;
  }
  const uint8_t* tail = d + 1 + 2 * w.comps;
  if (tail[0] != 0 || tail[1] != 63 || tail[2] != 0) return JPG_BAD_SCAN;
  return JPG_OK;
}

// Entropy-coded data from `p` to EOI, which must be the last two bytes.
JpegCheck walkScan(const uint8_t* buf, size_t len, size_t p, bool restarts) {
  while (p < len) {
    if (buf[p] != 0xFF) { p++; continue; }
    if (len - p < 2) return JPG_TRUNCATED;
    const uint8_t c = buf[p + 1];
    if (c == 0x00 || (restarts && c >= 0xD0 && c <= 0xD7)) { p += 2; continue; }
    if (c != 0xD9) return JPG_BAD_MARKER;
    return p + 2 == len ? JPG_OK : JPG_TRAILING;
  }
  return JPG_TRUNCATED;
}

bool standalone(uint8_t m) {
  return m == 0x01 || (m >= 0xD0 && m <= 0xD9);   // TEM, RSTn, SOI, EOI
}

bool decoderLoads(uint8_t m) {
  return m == 0xC0 || m == 0xC4 || m == 0xDB || m == 0xDD || m == 0xDA;
}

// One marker segment before the scan. *scan is set when it was the SOS.
JpegCheck walkSegment(Walk& w, uint8_t m, const uint8_t* d, size_t n, uint16_t width,
                      uint16_t height, bool* scan) {
  if (decoderLoads(m) && n > kDecoderSegMax) return JPG_BAD_SEGMENT;
  if ((m >= 0xE0 && m <= 0xEF) || m == 0xFE) return JPG_OK;   // APPn, COM: skipped
  switch (m) {
    case 0xDB: return walkDqt(w, d, n);
    case 0xC4: return walkDht(w, d, n);
    case 0xC0: return walkSof(w, d, n, width, height);
    case 0xDD:
      if (n != 2) return JPG_BAD_SEGMENT;
      w.restart = be16(d);
      return JPG_OK;
    case 0xDA:
      *scan = true;
      return walkSos(w, d, n);
    default:
      break;
  }
  // Every other frame type, and DAC: progressive, extended, lossless or
  // arithmetic-coded. TJpgDec does baseline Huffman only.
  if (m >= 0xC1 && m <= 0xCF) return JPG_UNSUPPORTED;
  return JPG_BAD_MARKER;
}
}  // namespace

JpegCheck jpegCheck(const uint8_t* buf, size_t len, uint16_t width, uint16_t height,
                    size_t maxLen, JpegInfo* out) {
  if (!buf || len < 4) return JPG_TOO_SHORT;
  if (len > maxLen) return JPG_TOO_BIG;
  if (buf[0] != 0xFF || buf[1] != 0xD8) return JPG_BAD_SOI;
  Walk w = {};
  size_t pos = 2;
  for (;;) {
    if (len - pos < 2) return JPG_TRUNCATED;
    if (buf[pos] != 0xFF) return JPG_BAD_MARKER;
    const uint8_t m = buf[pos + 1];
    if (m == 0xFF || standalone(m)) return JPG_BAD_MARKER;   // fill, or out of place
    if (len - pos < 4) return JPG_TRUNCATED;
    const size_t segLen = be16(buf + pos + 2);
    if (segLen < 2) return JPG_BAD_SEGMENT;
    // Compared against what is left, so a 0xFFFF length cannot wrap a sum.
    if (segLen - 2 > len - pos - 4) return JPG_TRUNCATED;
    bool scan = false;
    const JpegCheck r = walkSegment(w, m, buf + pos + 4, segLen - 2, width, height, &scan);
    if (r != JPG_OK) return r;
    pos += 2 + segLen;
    if (scan) break;
  }
  const JpegCheck r = walkScan(buf, len, pos, w.restart != 0);
  if (r == JPG_OK && out) {
    out->width = w.width;
    out->height = w.height;
    out->comps = w.comps;
    out->ySampling = w.samp[0];
    out->restart = w.restart;
  }
  return r;
}

const char* jpegCheckName(JpegCheck r) {
  switch (r) {
    case JPG_OK:          return "ok";
    case JPG_TOO_SHORT:   return "too-short";
    case JPG_TOO_BIG:     return "too-big";
    case JPG_BAD_SOI:     return "bad-soi";
    case JPG_BAD_MARKER:  return "bad-marker";
    case JPG_UNSUPPORTED: return "unsupported";
    case JPG_BAD_SEGMENT: return "bad-segment";
    case JPG_BAD_DIMS:    return "bad-dims";
    case JPG_BAD_FORMAT:  return "bad-format";
    case JPG_BAD_TABLE:   return "bad-table";
    case JPG_BAD_SCAN:    return "bad-scan";
    case JPG_TRUNCATED:   return "truncated";
    case JPG_TRAILING:    return "trailing";
  }
  return "?";
}
