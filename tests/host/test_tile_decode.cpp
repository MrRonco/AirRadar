// Host tests for logic/tile_decode: a tile body through jpeg_check and the
// vendored TJpgDec into one slot of a mosaic, exactly as the map task runs
// it. Every image is synthetic (jpeg_builder.h); the expected pixel is
// arithmetic, never read back from the code under test (rule 27).
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "minitest.h"
#include "jpeg_builder.h"
#include "logic/tile_decode.h"

using jpegb::Bytes;
using jpegb::JpegSpec;
using jpegb::jpegBuild;

namespace {
const uint16_t kEdge = 256;
const size_t   kStride = 3 * kEdge;          // a mosaic three tiles wide
const size_t   kRows = 2 * kEdge;            // and two high
const uint16_t kCanary = 0xA55A;
const size_t   kCap = 80 * 1024;

int clip(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
// TJpgDec's own YCbCr -> RGB in 8.8 fixed point, then the swap565 pack.
uint16_t expectSwap565(int y, int cb, int cr) {
  cb -= 128;
  cr -= 128;
  const int r = clip(y + ((358 * cr) >> 8));
  const int g = clip(y - ((88 * cb + 182 * cr) >> 8));
  const int b = clip(y + ((453 * cb) >> 8));
  const uint16_t v = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  return (uint16_t)((v >> 8) | (v << 8));
}

struct Mosaic {
  std::vector<uint16_t> px;
  Mosaic() : px(kStride * kRows, kCanary) {}
  uint16_t* slot(int gx, int gy) { return &px[(size_t)gy * kEdge * kStride + (size_t)gx * kEdge]; }
  bool inSlot(size_t i, int gx, int gy) const {
    const size_t x = i % kStride, y = i / kStride;
    return x >= (size_t)gx * kEdge && x < (size_t)(gx + 1) * kEdge &&
           y >= (size_t)gy * kEdge && y < (size_t)(gy + 1) * kEdge;
  }
  // Every pixel of slot (gx,gy) equals v, and every pixel outside it is the canary.
  bool onlySlotIs(int gx, int gy, uint16_t v) const {
    for (size_t i = 0; i < px.size(); i++)
      if (px[i] != (inSlot(i, gx, gy) ? v : kCanary)) return false;
    return true;
  }
  bool untouched() const {
    for (uint16_t p : px)
      if (p != kCanary) return false;
    return true;
  }
};

// The pool on the heap at its exact size, so ASan sees one byte either side.
struct Pool {
  void* p;
  size_t n;
  explicit Pool(size_t bytes = kTileJpegPoolBytes) : p(malloc(bytes)), n(bytes) {}
  ~Pool() { free(p); }
};

TileDecodeResult decode(const Bytes& b, Mosaic& m, int gx, int gy, JpegCheck* why = nullptr,
                        int* jdr = nullptr, size_t poolBytes = kTileJpegPoolBytes) {
  Pool pool(poolBytes);
  return tileDecodeJpeg(b.data(), b.size(), kCap, kEdge, m.slot(gx, gy), kStride, pool.p,
                        pool.n, why, jdr);
}
}  // namespace

TEST(tile_decode_every_shape_lands_exactly_in_its_slot) {
  JpegSpec s;
  s.y = 34;            // Esri's open-water grey, roughly
  s.cb = 130;
  s.cr = 124;
  const uint16_t want = expectSwap565(34, 130, 124);
  const uint8_t samp[] = {0x11, 0x21, 0x22};
  for (uint8_t ys : samp) {
    s.ySamp = ys;
    Mosaic m;
    CHECK_EQ((int)decode(jpegBuild(s), m, 1, 1), (int)TDEC_OK);
    CHECK(m.onlySlotIs(1, 1, want));
  }
  JpegSpec g;
  g.comps = 1;
  g.y = 200;
  Mosaic mg;
  CHECK_EQ((int)decode(jpegBuild(g), mg, 2, 0), (int)TDEC_OK);
  CHECK(mg.onlySlotIs(2, 0, expectSwap565(200, 128, 128)));
  JpegSpec r;
  r.dri = 7;
  r.y = 90;
  r.ySamp = 0x22;
  Mosaic mr;
  CHECK_EQ((int)decode(jpegBuild(r), mr, 0, 1), (int)TDEC_OK);
  CHECK(mr.onlySlotIs(0, 1, expectSwap565(90, 128, 128)));
}

TEST(tile_decode_extremes_clip_like_the_decoder) {
  JpegSpec s;
  s.y = 255;
  s.cb = 255;
  s.cr = 0;
  Mosaic m;
  CHECK_EQ((int)decode(jpegBuild(s), m, 0, 0), (int)TDEC_OK);
  CHECK(m.onlySlotIs(0, 0, expectSwap565(255, 255, 0)));
  s.y = 0;
  s.cb = 0;
  s.cr = 255;
  Mosaic n;
  CHECK_EQ((int)decode(jpegBuild(s), n, 0, 0), (int)TDEC_OK);
  CHECK(n.onlySlotIs(0, 0, expectSwap565(0, 0, 255)));
}

TEST(tile_decode_texture_is_not_flat_and_stays_in_its_slot) {
  JpegSpec s;
  s.texture = true;
  s.y = 100;
  Mosaic m;
  CHECK_EQ((int)decode(jpegBuild(s), m, 1, 0), (int)TDEC_OK);
  size_t differing = 0, outside = 0;
  const uint16_t flat = expectSwap565(100, 128, 128);
  for (size_t i = 0; i < m.px.size(); i++) {
    if (m.inSlot(i, 1, 0)) differing += m.px[i] != flat;
    else outside += m.px[i] != kCanary;
  }
  CHECK(differing > 1000);
  CHECK_EQ(outside, (size_t)0);
}

// The validator runs first and the decoder never sees what it refuses.
TEST(tile_decode_refuses_before_decoding) {
  JpegSpec s;
  s.sof = 0xC2;
  Mosaic m;
  JpegCheck why = JPG_OK;
  CHECK_EQ((int)decode(jpegBuild(s), m, 0, 0, &why), (int)TDEC_INVALID);
  CHECK_EQ((int)why, (int)JPG_UNSUPPORTED);
  CHECK(m.untouched());
  JpegSpec w;
  w.w = 128;
  w.h = 128;
  CHECK_EQ((int)decode(jpegBuild(w), m, 0, 0, &why), (int)TDEC_INVALID);
  CHECK_EQ((int)why, (int)JPG_BAD_DIMS);
  CHECK(m.untouched());
  Pool pool;
  Bytes big = jpegBuild(JpegSpec());
  CHECK_EQ((int)tileDecodeJpeg(big.data(), big.size(), big.size() - 1, kEdge, m.slot(0, 0),
                               kStride, pool.p, pool.n, &why, nullptr),
           (int)TDEC_INVALID);
  CHECK_EQ((int)why, (int)JPG_TOO_BIG);
}

// TJpgDec R0.01c adds an AC zero run to the coefficient index and only then
// tests it against 63, so a run that lands past 63 indexes its 64-entry
// zig-zag table out of bounds and stores a coefficient at whatever position
// that byte names -- up to 1 KB past the IDCT buffer. The file is
// structurally perfect (jpeg_check passes it); only decoding finds it.
TEST(tile_decode_ac_run_past_63_is_a_decode_error) {
  JpegSpec s;
  s.acOverflow = true;
  const Bytes b = jpegBuild(s);
  CHECK_EQ((int)jpegCheck(b.data(), b.size(), kEdge, kEdge, kCap, nullptr), (int)JPG_OK);
  Mosaic m;
  int jdr = -1;
  CHECK_EQ((int)decode(b, m, 0, 0, nullptr, &jdr), (int)TDEC_DECODE);
  CHECK_EQ(jdr, 6);                                    // JDR_FMT1
}

// The scan's first byte lands on a 512-byte boundary of the input buffer, so
// TJpgDec's read pointer starts one byte BEFORE the buffer -- which is the
// first allocation in the pool, i.e. one byte before the caller's memory.
TEST(tile_decode_scan_on_a_buffer_boundary) {
  for (int target : {1024, 1536, 2048}) {
    Bytes b = jpegBuild(JpegSpec());
    const size_t sos = jpegb::jpegSegment(b, 0xDA);
    const size_t scan = sos + 2 + (((size_t)b[sos + 2] << 8) | b[sos + 3]);
    // A COM segment of exactly the size that moves the scan to `target`.
    const size_t pad = (size_t)target - scan - 4;
    Bytes com = {0xFF, 0xFE, (uint8_t)((pad + 2) >> 8), (uint8_t)(pad + 2)};
    com.resize(4 + pad, 'p');
    b.insert(b.begin() + 2, com.begin(), com.end());
    const size_t sos2 = jpegb::jpegSegment(b, 0xDA);
    CHECK_EQ(sos2 + 2 + (((size_t)b[sos2 + 2] << 8) | b[sos2 + 3]), (size_t)target);
    Mosaic m;
    CHECK_EQ((int)decode(b, m, 0, 0), (int)TDEC_OK);
    CHECK(m.onlySlotIs(0, 0, expectSwap565(128, 128, 128)));
  }
}

// The largest tables jpeg_check admits, with the largest MCU, fit the pool;
// a pool too small for them fails cleanly instead of writing past its end.
TEST(tile_decode_worst_case_fits_the_pool_and_a_small_pool_fails_clean) {
  JpegSpec s;
  s.ySamp = 0x22;
  s.y = 60;
  Bytes b = jpegBuild(s);
  for (uint8_t id : {(uint8_t)2, (uint8_t)3}) {
    Bytes q = {0xFF, 0xDB, 0x00, 67, id};
    q.resize(4 + 65, 1);
    b.insert(b.begin() + (long)jpegb::jpegSegment(b, 0xC0), q.begin(), q.end());
  }
  Mosaic m;
  CHECK_EQ((int)decode(b, m, 0, 0), (int)TDEC_OK);
  CHECK(m.onlySlotIs(0, 0, expectSwap565(60, 128, 128)));
  int jdr = -1;
  Mosaic n;
  CHECK_EQ((int)decode(b, n, 0, 0, nullptr, &jdr, 1024), (int)TDEC_DECODE);
  CHECK_EQ(jdr, 3);                                    // JDR_MEM1
  CHECK_EQ((int)decode(b, n, 0, 0, nullptr, &jdr, 16), (int)TDEC_DECODE);
}

TEST(tile_decode_bad_args) {
  const Bytes b = jpegBuild(JpegSpec());
  Mosaic m;
  Pool pool;
  CHECK_EQ((int)tileDecodeJpeg(nullptr, 10, kCap, kEdge, m.slot(0, 0), kStride, pool.p, pool.n,
                               nullptr, nullptr),
           (int)TDEC_BAD_ARGS);
  CHECK_EQ((int)tileDecodeJpeg(b.data(), b.size(), kCap, kEdge, nullptr, kStride, pool.p,
                               pool.n, nullptr, nullptr),
           (int)TDEC_BAD_ARGS);
  CHECK_EQ((int)tileDecodeJpeg(b.data(), b.size(), kCap, kEdge, m.slot(0, 0), kStride, nullptr,
                               pool.n, nullptr, nullptr),
           (int)TDEC_BAD_ARGS);
  // A stride narrower than the tile would make rows overlap.
  CHECK_EQ((int)tileDecodeJpeg(b.data(), b.size(), kCap, kEdge, m.slot(0, 0), kEdge - 1, pool.p,
                               pool.n, nullptr, nullptr),
           (int)TDEC_BAD_ARGS);
  CHECK(m.untouched());
}

// An edge that is not a whole number of 16 px MCUs would take the decoder's
// partial-MCU squeeze (ar_tjpgd.c patch 9). The device's tiles are 256; any
// other edge is a caller bug, refused before the body is even looked at.
TEST(tile_decode_edge_must_be_whole_mcus) {
  JpegSpec s;
  s.w = s.h = 250;
  const Bytes b = jpegBuild(s);
  Mosaic m;
  Pool pool;
  JpegCheck why = JPG_OK;
  for (uint16_t edge : {(uint16_t)250, (uint16_t)8, (uint16_t)255, (uint16_t)0}) {
    CHECK_EQ((int)tileDecodeJpeg(b.data(), b.size(), kCap, edge, m.slot(0, 0), kStride, pool.p,
                                 pool.n, &why, nullptr),
             (int)TDEC_BAD_ARGS);
  }
  CHECK_EQ((int)why, (int)JPG_OK);                     // refused before jpeg_check ran
  CHECK(m.untouched());
}

// The decoder carves int32 quantisers, uint16 Huffman codes and an int32 IDCT
// buffer out of the pool, each at a multiple of 4 from its start: a pool that
// is not 4-aligned makes every one of them a misaligned access (on the
// ESP32-S3 a LoadStoreAlignment exception, not just slow). Refused, not
// realigned: the pool's size is the caller's arithmetic, and shrinking it
// silently would turn a caller bug into an occasional JDR_MEM1.
TEST(tile_decode_pool_must_be_word_aligned) {
  const Bytes b = jpegBuild(JpegSpec());
  Mosaic m;
  Pool pool(kTileJpegPoolBytes + 8);
  JpegCheck why = JPG_OK;
  for (size_t off : {(size_t)1, (size_t)2, (size_t)3}) {
    CHECK_EQ((int)tileDecodeJpeg(b.data(), b.size(), kCap, kEdge, m.slot(0, 0), kStride,
                                 (uint8_t*)pool.p + off, kTileJpegPoolBytes, &why, nullptr),
             (int)TDEC_BAD_ARGS);
  }
  CHECK_EQ((int)why, (int)JPG_OK);                     // refused before jpeg_check ran
  CHECK(m.untouched());
  CHECK_EQ((int)tileDecodeJpeg(b.data(), b.size(), kCap, kEdge, m.slot(0, 0), kStride,
                               (uint8_t*)pool.p + 4, kTileJpegPoolBytes, nullptr, nullptr),
           (int)TDEC_OK);
}

// The output callback's own bounds check, driven directly: a valid decode
// never produces a rectangle outside the tile, so nothing else reaches it
// (the code review's mutant that deleted the right/bottom test survived the
// whole suite). Slot (1,0) of the 3x2 mosaic: a rectangle one pixel past the
// right edge would land in slot (2,0), one past the bottom in slot (1,1).
TEST(tile_write_rect_refuses_anything_outside_the_tile) {
  Mosaic m;
  uint8_t rgb[16 * 16 * 3];
  memset(rgb, 0xFF, sizeof(rgb));
  const uint16_t e = kEdge;
  struct R { uint32_t l, r, t, b; };
  // ...including bounds that would wrap to 0 in 16 bits (JRECT is 32-bit).
  const uint32_t w = 0x10000;
  for (const R& r : {R{e - 8u, e, 0, 7}, R{0, 7, e - 8u, e}, R{e - 1u, e + 14u, e - 1u, e + 14u},
                     R{e, e, 0, 0}, R{0, 0, e, e}, R{8, 7, 0, 7}, R{0, 7, 8, 7}, R{w, w, 0, 0},
                     R{0, 0, w, w}}) {
    CHECK(!tileWriteRect(m.slot(1, 0), kStride, kEdge, rgb, r.l, r.r, r.t, r.b));
  }
  CHECK(m.untouched());
  // The last pixel of the tile is inside: written, and nothing else.
  CHECK(tileWriteRect(m.slot(1, 0), kStride, kEdge, rgb, e - 1, e - 1, e - 1, e - 1));
  size_t changed = 0;
  for (size_t i = 0; i < m.px.size(); i++) changed += m.px[i] != kCanary;
  CHECK_EQ(changed, (size_t)1);
  CHECK_EQ(m.slot(1, 0)[(size_t)(e - 1) * kStride + (e - 1)], (uint16_t)0xFFFF);
}

TEST(tile_decode_names) {
  CHECK(strcmp(tileDecodeName(TDEC_OK), "ok") == 0);
  CHECK(strcmp(tileDecodeName(TDEC_INVALID), "invalid") == 0);
  CHECK(strcmp(tileDecodeName(TDEC_DECODE), "decode-error") == 0);
  CHECK(strcmp(tileDecodeName(TDEC_BAD_ARGS), "bad-args") == 0);
  CHECK(strcmp(tileDecodeName((TileDecodeResult)99), "?") == 0);
}
