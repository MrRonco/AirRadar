// Host tests for logic/jpeg_check: the structural gate in front of the tile
// JPEG decoder (v7.3.0, Esri tiles). Every input is built by jpeg_builder.h
// and then damaged on purpose; nothing here is a real tile.
#include <string.h>
#include "minitest.h"
#include "jpeg_builder.h"
#include "logic/jpeg_check.h"

using jpegb::Bytes;
using jpegb::JpegSpec;
using jpegb::jpegBuild;
using jpegb::jpegSegment;

namespace {
const size_t kCap = 80 * 1024;

JpegCheck check(const Bytes& b, JpegInfo* info = nullptr) {
  return jpegCheck(b.data(), b.size(), 256, 256, kCap, info);
}
size_t segLen(const Bytes& b, size_t off) { return ((size_t)b[off + 2] << 8) | b[off + 3]; }
// Replace the body of the nth `marker` segment, fixing its length field.
Bytes withBody(const Bytes& b, uint8_t marker, int nth, const Bytes& body) {
  const size_t off = jpegSegment(b, marker, nth);
  Bytes out(b.begin(), b.begin() + (long)off);
  jpegb::seg(out, marker, body);
  out.insert(out.end(), b.begin() + (long)(off + 2 + segLen(b, off)), b.end());
  return out;
}
Bytes bodyOf(const Bytes& b, uint8_t marker, int nth = 0) {
  const size_t off = jpegSegment(b, marker, nth);
  return Bytes(b.begin() + (long)off + 4, b.begin() + (long)(off + 2 + segLen(b, off)));
}
// Insert a whole segment just before the nth `before` segment.
Bytes insertBefore(const Bytes& b, uint8_t before, uint8_t marker, const Bytes& body) {
  const size_t off = jpegSegment(b, before);
  Bytes out(b.begin(), b.begin() + (long)off);
  jpegb::seg(out, marker, body);
  out.insert(out.end(), b.begin() + (long)off, b.end());
  return out;
}
size_t scanStart(const Bytes& b) {
  const size_t sos = jpegSegment(b, 0xDA);
  return sos + 2 + segLen(b, sos);
}
}  // namespace

TEST(jpeg_accepts_every_tile_shape_the_decoder_implements) {
  JpegSpec s;
  JpegInfo info = {};
  CHECK_EQ((int)check(jpegBuild(s), &info), (int)JPG_OK);
  CHECK_EQ((int)info.width, 256);
  CHECK_EQ((int)info.height, 256);
  CHECK_EQ((int)info.comps, 3);
  CHECK_EQ((int)info.ySampling, 0x11);
  CHECK_EQ((int)info.restart, 0);
  s.ySamp = 0x22;
  CHECK_EQ((int)check(jpegBuild(s), &info), (int)JPG_OK);
  CHECK_EQ((int)info.ySampling, 0x22);
  s.ySamp = 0x21;
  CHECK_EQ((int)check(jpegBuild(s)), (int)JPG_OK);
  JpegSpec g;
  g.comps = 1;
  CHECK_EQ((int)check(jpegBuild(g), &info), (int)JPG_OK);
  CHECK_EQ((int)info.comps, 1);
  JpegSpec r;
  r.dri = 7;
  CHECK_EQ((int)check(jpegBuild(r), &info), (int)JPG_OK);
  CHECK_EQ((int)info.restart, 7);
  JpegSpec n;
  n.app0 = false;
  n.texture = true;
  CHECK_EQ((int)check(jpegBuild(n)), (int)JPG_OK);
  CHECK_EQ((int)jpegCheck(jpegBuild(n).data(), jpegBuild(n).size(), 256, 256, kCap, nullptr),
           (int)JPG_OK);   // out may be null
  // A comment segment is skipped by the decoder, so it may be any size.
  CHECK_EQ((int)check(insertBefore(jpegBuild(s), 0xDB, 0xFE, Bytes(3000, 'x'))), (int)JPG_OK);
}

TEST(jpeg_rejects_every_truncation) {
  const Bytes full = jpegBuild(JpegSpec());
  int accepted = 0;
  for (size_t n = 0; n < full.size(); n++) {
    if (jpegCheck(full.data(), n, 256, 256, kCap, nullptr) == JPG_OK) accepted++;
  }
  CHECK_EQ(accepted, 0);
  CHECK_EQ((int)jpegCheck(full.data(), full.size() - 1, 256, 256, kCap, nullptr),
           (int)JPG_TRUNCATED);
  CHECK_EQ((int)jpegCheck(full.data(), scanStart(full) + 10, 256, 256, kCap, nullptr),
           (int)JPG_TRUNCATED);
}

TEST(jpeg_rejects_soi_null_and_size) {
  const Bytes b = jpegBuild(JpegSpec());
  CHECK_EQ((int)jpegCheck(nullptr, 100, 256, 256, kCap, nullptr), (int)JPG_TOO_SHORT);
  CHECK_EQ((int)jpegCheck(b.data(), 0, 256, 256, kCap, nullptr), (int)JPG_TOO_SHORT);
  CHECK_EQ((int)jpegCheck(b.data(), 3, 256, 256, kCap, nullptr), (int)JPG_TOO_SHORT);
  CHECK_EQ((int)jpegCheck(b.data(), b.size(), 256, 256, b.size() - 1, nullptr),
           (int)JPG_TOO_BIG);
  Bytes x = b;
  x[1] = 0xD9;
  CHECK_EQ((int)check(x), (int)JPG_BAD_SOI);
  Bytes png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  png.resize(200, 0);
  CHECK_EQ((int)check(png), (int)JPG_BAD_SOI);
}

TEST(jpeg_rejects_wrong_dimensions) {
  JpegSpec s;
  const int bad[][2] = {{255, 256}, {256, 255}, {512, 256}, {256, 512}, {0, 256}, {256, 0},
                        {1, 1}, {65535, 65535}};
  for (const auto& d : bad) {
    s.w = d[0];
    s.h = d[1];
    if (s.w == 0 || s.h == 0 || s.w > 1024) {
      // The builder cannot encode those; patch the frame header instead.
      Bytes b = jpegBuild(JpegSpec());
      Bytes sof = bodyOf(b, 0xC0);
      sof[1] = (uint8_t)(d[1] >> 8); sof[2] = (uint8_t)d[1];
      sof[3] = (uint8_t)(d[0] >> 8); sof[4] = (uint8_t)d[0];
      CHECK_EQ((int)check(withBody(b, 0xC0, 0, sof)), (int)JPG_BAD_DIMS);
    } else {
      CHECK_EQ((int)check(jpegBuild(s)), (int)JPG_BAD_DIMS);
    }
  }
  // The caller's size is the authority: a 128-px caller refuses a 256 tile.
  const Bytes b = jpegBuild(JpegSpec());
  CHECK_EQ((int)jpegCheck(b.data(), b.size(), 128, 128, kCap, nullptr), (int)JPG_BAD_DIMS);
}

TEST(jpeg_rejects_progressive_and_every_other_frame_type) {
  const uint8_t sofs[] = {0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF};
  for (uint8_t m : sofs) {
    JpegSpec s;
    s.sof = m;
    CHECK_EQ((int)check(jpegBuild(s)), (int)JPG_UNSUPPORTED);
  }
  // Arithmetic-coding conditioning tables: never baseline.
  CHECK_EQ((int)check(insertBefore(jpegBuild(JpegSpec()), 0xDA, 0xCC, Bytes{0x00, 0x10})),
           (int)JPG_UNSUPPORTED);
  // A second SOF0 (the decoder would take the last one's size).
  const Bytes b = jpegBuild(JpegSpec());
  CHECK_EQ((int)check(insertBefore(b, 0xDA, 0xC0, bodyOf(b, 0xC0))), (int)JPG_BAD_FORMAT);
}

TEST(jpeg_rejects_markers_that_do_not_belong) {
  const Bytes b = jpegBuild(JpegSpec());
  // RSTn, TEM, EOI and reserved codes before the scan.
  const uint8_t bad[] = {0xD0, 0xD7, 0x01, 0xD9, 0xD8, 0xF0, 0x02, 0xBF};
  for (uint8_t m : bad) {
    Bytes x = b;
    const size_t off = jpegSegment(x, 0xDB);
    x.insert(x.begin() + (long)off, {0xFF, m, 0x00, 0x04, 0x00, 0x00});
    CHECK(check(x) != JPG_OK);
  }
  // Fill bytes before a marker: legal JPEG, never what a tile server sends,
  // and a path the decoder handles differently from everything else.
  Bytes f = b;
  f.insert(f.begin() + (long)jpegSegment(f, 0xDB), 0xFF);
  CHECK_EQ((int)check(f), (int)JPG_BAD_MARKER);
  // Not a marker at all where a segment should start.
  Bytes g = b;
  g[jpegSegment(g, 0xDB)] = 0x00;
  CHECK_EQ((int)check(g), (int)JPG_BAD_MARKER);
}

TEST(jpeg_rejects_segment_lengths_that_lie) {
  const Bytes b = jpegBuild(JpegSpec());
  const uint8_t segs[] = {0xE0, 0xDB, 0xC0, 0xC4, 0xDA};
  for (uint8_t m : segs) {
    for (uint16_t len : {(uint16_t)0, (uint16_t)1}) {
      Bytes x = b;
      jpegb::setLen(x, jpegSegment(x, m), len);
      CHECK_EQ((int)check(x), (int)JPG_BAD_SEGMENT);
    }
    Bytes y = b;                     // runs past the end of the buffer
    jpegb::setLen(y, jpegSegment(y, m), 0xFFFF);
    CHECK(check(y) == JPG_TRUNCATED || check(y) == JPG_BAD_SEGMENT);
    Bytes z = b;                     // one byte short of its own content
    const size_t off = jpegSegment(z, m);
    if (m != 0xE0) {
      jpegb::setLen(z, off, (uint16_t)(segLen(z, off) - 1));
      CHECK(check(z) != JPG_OK);
    }
  }
  // A table segment larger than the decoder's 512-byte input buffer.
  Bytes q(65 * 8, 1);
  for (int t = 0; t < 8; t++) q[(size_t)t * 65] = (uint8_t)(t & 3);
  CHECK(check(withBody(b, 0xDB, 0, q)) != JPG_OK);
  // DRI is exactly two bytes.
  JpegSpec r;
  r.dri = 4;
  Bytes d = jpegBuild(r);
  CHECK_EQ((int)check(withBody(d, 0xDD, 0, Bytes{0, 4, 0})), (int)JPG_BAD_SEGMENT);
}

TEST(jpeg_rejects_bad_frame_headers) {
  const Bytes b = jpegBuild(JpegSpec());
  const Bytes sof = bodyOf(b, 0xC0);
  Bytes p = sof;
  p[0] = 12;                                         // 12-bit precision
  CHECK_EQ((int)check(withBody(b, 0xC0, 0, p)), (int)JPG_BAD_FORMAT);
  for (uint8_t ys : {(uint8_t)0x12, (uint8_t)0x44, (uint8_t)0x31, (uint8_t)0x00, (uint8_t)0x13}) {
    Bytes y = sof;
    y[7] = ys;
    CHECK_EQ((int)check(withBody(b, 0xC0, 0, y)), (int)JPG_BAD_FORMAT);
  }
  Bytes c = sof;
  c[10] = 0x22;                                      // subsampled chroma
  CHECK_EQ((int)check(withBody(b, 0xC0, 0, c)), (int)JPG_BAD_FORMAT);
  Bytes t = sof;
  t[8] = 4;                                          // quantiser id 4
  CHECK_EQ((int)check(withBody(b, 0xC0, 0, t)), (int)JPG_BAD_FORMAT);
  Bytes u = sof;
  u[8] = 3;                                          // valid id, never defined
  CHECK_EQ((int)check(withBody(b, 0xC0, 0, u)), (int)JPG_BAD_SCAN);
  // Component counts: the header length follows the count, so both lie or
  // neither does.
  Bytes n2 = sof;
  n2[5] = 2;
  CHECK(check(withBody(b, 0xC0, 0, n2)) != JPG_OK);
  Bytes n2s(sof.begin(), sof.begin() + 12);
  n2s[5] = 2;
  CHECK_EQ((int)check(withBody(b, 0xC0, 0, n2s)), (int)JPG_BAD_FORMAT);
  Bytes n4 = sof;
  n4[5] = 4;
  n4.insert(n4.end(), {4, 0x11, 1});
  CHECK_EQ((int)check(withBody(b, 0xC0, 0, n4)), (int)JPG_BAD_FORMAT);
  // Grey must be 1x1: TJpgDec would build a 16x16 MCU of one block.
  JpegSpec g;
  g.comps = 1;
  const Bytes gb = jpegBuild(g);
  Bytes gs = bodyOf(gb, 0xC0);
  gs[7] = 0x22;
  CHECK_EQ((int)check(withBody(gb, 0xC0, 0, gs)), (int)JPG_BAD_FORMAT);
}

TEST(jpeg_rejects_bad_quantisation_tables) {
  const Bytes b = jpegBuild(JpegSpec());
  Bytes q = bodyOf(b, 0xDB);
  Bytes p16 = q;
  p16[0] = 0x10;                                     // 16-bit table
  CHECK_EQ((int)check(withBody(b, 0xDB, 0, p16)), (int)JPG_BAD_TABLE);
  Bytes id4 = q;
  id4[0] = 0x04;
  CHECK_EQ((int)check(withBody(b, 0xDB, 0, id4)), (int)JPG_BAD_TABLE);
  // Not a whole number of tables: TJpgDec's loop would never terminate.
  Bytes odd = q;
  odd.push_back(1);
  CHECK_EQ((int)check(withBody(b, 0xDB, 0, odd)), (int)JPG_BAD_SEGMENT);
  CHECK_EQ((int)check(withBody(b, 0xDB, 0, Bytes{})), (int)JPG_BAD_SEGMENT);
  // Five tables in all is more than any tile needs (and more pool).
  Bytes many = b;
  for (int i = 0; i < 4; i++) many = insertBefore(many, 0xC0, 0xDB, q);
  CHECK_EQ((int)check(many), (int)JPG_BAD_TABLE);
  // Two tables in one segment is fine.
  Bytes two = q;
  Bytes q1 = bodyOf(b, 0xDB, 1);
  two.insert(two.end(), q1.begin(), q1.end());
  Bytes merged = withBody(b, 0xDB, 0, two);
  const size_t second = jpegSegment(merged, 0xDB, 1);
  merged.erase(merged.begin() + (long)second,
               merged.begin() + (long)(second + 2 + segLen(merged, second)));
  CHECK_EQ((int)check(merged), (int)JPG_OK);
}

TEST(jpeg_rejects_bad_huffman_tables) {
  const Bytes b = jpegBuild(JpegSpec());
  const Bytes dc = bodyOf(b, 0xC4, 0), ac = bodyOf(b, 0xC4, 1);
  Bytes cls = dc;
  cls[0] = 0x20;                                     // class 2
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, cls)), (int)JPG_BAD_TABLE);
  Bytes num = dc;
  num[0] = 0x02;                                     // table 2
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, num)), (int)JPG_BAD_TABLE);
  // Counts that overrun the segment: TJpgDec would memcpy past it.
  Bytes over = dc;
  over[16] = 200;
  CHECK(check(withBody(b, 0xC4, 0, over)) != JPG_OK);
  // A segment with a partial second table.
  Bytes partial = dc;
  partial.insert(partial.end(), {0x01, 0, 1});
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, partial)), (int)JPG_BAD_SEGMENT);
  // An empty table, too many DC symbols, too many AC symbols.
  Bytes empty(17, 0);
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, empty)), (int)JPG_BAD_TABLE);
  Bytes dc13 = {0x00, 0, 0, 0, 13, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  for (int i = 0; i < 13; i++) dc13.push_back((uint8_t)(i % 12));
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, dc13)), (int)JPG_BAD_TABLE);
  Bytes ac163 = {0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 163};
  for (int i = 0; i < 163; i++) ac163.push_back(0x01);
  CHECK_EQ((int)check(withBody(b, 0xC4, 1, ac163)), (int)JPG_BAD_TABLE);
  // Not a prefix code: three codes of length 1.
  Bytes kraft = {0x00, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2};
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, kraft)), (int)JPG_BAD_TABLE);
  // Symbols outside baseline: DC category 12+ and AC size 11+ make the decoder
  // shift by more bits than it can extract.
  Bytes dcSym = dc;
  dcSym[17 + 11] = 12;
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, dcSym)), (int)JPG_BAD_TABLE);
  Bytes dcBig = dc;
  dcBig[17 + 11] = 0xFF;
  CHECK_EQ((int)check(withBody(b, 0xC4, 0, dcBig)), (int)JPG_BAD_TABLE);
  Bytes acSym = ac;
  acSym[17] = 0x0B;                                  // run 0, size 11
  CHECK_EQ((int)check(withBody(b, 0xC4, 1, acSym)), (int)JPG_BAD_TABLE);
  // Five tables in all.
  Bytes many = insertBefore(b, 0xDA, 0xC4, dc);
  CHECK_EQ((int)check(many), (int)JPG_BAD_TABLE);
}

TEST(jpeg_rejects_bad_scan_headers) {
  const Bytes b = jpegBuild(JpegSpec());
  const Bytes sos = bodyOf(b, 0xDA);
  Bytes ns = sos;                                    // two components in the scan
  ns[0] = 2;
  ns.erase(ns.begin() + 5, ns.begin() + 7);
  CHECK_EQ((int)check(withBody(b, 0xDA, 0, ns)), (int)JPG_BAD_SCAN);
  Bytes lenLie = sos;
  lenLie.push_back(0);
  CHECK_EQ((int)check(withBody(b, 0xDA, 0, lenLie)), (int)JPG_BAD_SEGMENT);
  for (int i : {2, 4, 6}) {                          // table selectors
    for (uint8_t v : {(uint8_t)0x01, (uint8_t)0x10, (uint8_t)0x22, (uint8_t)(i == 2 ? 0x11 : 0x00)}) {
      Bytes t = sos;
      t[(size_t)i] = v;
      CHECK_EQ((int)check(withBody(b, 0xDA, 0, t)), (int)JPG_BAD_SCAN);
    }
  }
  Bytes order = sos;                                 // components out of frame order
  order[1] = 2;
  order[3] = 1;
  CHECK_EQ((int)check(withBody(b, 0xDA, 0, order)), (int)JPG_BAD_SCAN);
  for (int i : {7, 8, 9}) {                          // Ss, Se, Ah/Al
    Bytes t = sos;
    t[(size_t)i] = (uint8_t)(i == 8 ? 62 : 1);
    CHECK_EQ((int)check(withBody(b, 0xDA, 0, t)), (int)JPG_BAD_SCAN);
  }
  // A table the scan needs was never defined.
  Bytes noChroma = b;
  const size_t off = jpegSegment(noChroma, 0xC4, 3);
  noChroma.erase(noChroma.begin() + (long)off,
                 noChroma.begin() + (long)(off + 2 + segLen(noChroma, off)));
  CHECK_EQ((int)check(noChroma), (int)JPG_BAD_SCAN);
  Bytes noQt = b;
  const size_t q1 = jpegSegment(noQt, 0xDB, 1);
  noQt.erase(noQt.begin() + (long)q1, noQt.begin() + (long)(q1 + 2 + segLen(noQt, q1)));
  CHECK_EQ((int)check(noQt), (int)JPG_BAD_SCAN);
  // SOS before any frame header.
  Bytes early = b;
  const size_t sof = jpegSegment(early, 0xC0);
  early.erase(early.begin() + (long)sof, early.begin() + (long)(sof + 2 + segLen(early, sof)));
  CHECK_EQ((int)check(early), (int)JPG_BAD_SCAN);
}

TEST(jpeg_rejects_bad_entropy_data_markers) {
  JpegSpec s;
  s.texture = true;
  const Bytes b = jpegBuild(s);
  const size_t at = scanStart(b) + 40;
  const uint8_t inside[] = {0xD0, 0xC4, 0xDA, 0xDB, 0xE0, 0xFE, 0xD8, 0xFF, 0x01};
  for (uint8_t m : inside) {
    Bytes x = b;
    x.insert(x.begin() + (long)at, {0xFF, m});
    CHECK(check(x) != JPG_OK);
  }
  Bytes rst = b;                                     // RST without DRI
  rst.insert(rst.begin() + (long)at, {0xFF, 0xD3});
  CHECK_EQ((int)check(rst), (int)JPG_BAD_MARKER);
  JpegSpec r;
  r.dri = 9;
  CHECK_EQ((int)check(jpegBuild(r)), (int)JPG_OK);   // RST with DRI is fine
  // Bytes after EOI.
  Bytes tail = b;
  tail.push_back(0x00);
  CHECK_EQ((int)check(tail), (int)JPG_TRAILING);
  Bytes tail2 = b;
  tail2.insert(tail2.end(), {0xFF, 0xD9});
  CHECK_EQ((int)check(tail2), (int)JPG_TRAILING);
  // A lone 0xFF as the very last byte of the scan.
  Bytes lone(b.begin(), b.end() - 2);
  lone.push_back(0xFF);
  CHECK_EQ((int)check(lone), (int)JPG_TRUNCATED);
  // EOI before any scan.
  Bytes eoi(b.begin(), b.begin() + (long)jpegSegment(b, 0xDA));
  eoi.insert(eoi.end(), {0xFF, 0xD9});
  CHECK(check(eoi) != JPG_OK);
}

TEST(jpeg_check_names) {
  CHECK(strcmp(jpegCheckName(JPG_OK), "ok") == 0);
  CHECK(strcmp(jpegCheckName(JPG_TOO_SHORT), "too-short") == 0);
  CHECK(strcmp(jpegCheckName(JPG_TOO_BIG), "too-big") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_SOI), "bad-soi") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_MARKER), "bad-marker") == 0);
  CHECK(strcmp(jpegCheckName(JPG_UNSUPPORTED), "unsupported") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_SEGMENT), "bad-segment") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_DIMS), "bad-dims") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_FORMAT), "bad-format") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_TABLE), "bad-table") == 0);
  CHECK(strcmp(jpegCheckName(JPG_BAD_SCAN), "bad-scan") == 0);
  CHECK(strcmp(jpegCheckName(JPG_TRUNCATED), "truncated") == 0);
  CHECK(strcmp(jpegCheckName(JPG_TRAILING), "trailing") == 0);
  CHECK(strcmp(jpegCheckName((JpegCheck)99), "?") == 0);
}
