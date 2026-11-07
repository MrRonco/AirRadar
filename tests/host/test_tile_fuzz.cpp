// The tile JPEG path under hostile input, two ways:
//   1. regressions for each TJpgDec patch, driving the vendored decoder
//      DIRECTLY with no jpeg_check in front -- each patch must hold on its
//      own, because the validator is a policy and the decoder is the last
//      line (third_party/tjpgd/ar_tjpgd.c lists the patches);
//   2. a seeded mutation fuzz over synthetic tiles, through the device's own
//      tileDecodeJpeg() into a canaried mosaic AND through the bare decoder,
//      under ASan + UBSan. Fixed seed, so a failure reproduces.
// tileJpegFuzzOne() is also the oracle of the coverage-guided fuzzer
// (`make fuzz-tile`, fuzz_tile.cpp), and a libFuzzer target: build this file
// with -DAR_LIBFUZZER, which leaves out the unit tests (docs/TESTING.md 4.8).
#include <stdlib.h>
#include <string.h>
#include <random>
#include <vector>
#include "jpeg_builder.h"
#include "logic/tile_decode.h"
#include "third_party/tjpgd/ar_tjpgd.h"
#ifndef AR_LIBFUZZER
#include "minitest.h"
#endif

using jpegb::Bytes;
using jpegb::JpegSpec;
using jpegb::jpegBuild;

namespace {
const uint16_t kEdge = 256;
const size_t   kGuard = 4096;                 // canary pixels before and after the slot
const uint16_t kCanary = 0x5AA5;
#ifdef AR_JD_REDZONES
// The decoder's redzone hook (ar_tjpgd.c) puts ~64 B after every pool
// allocation; the device's exact 4 KB would fail most files with JDR_MEM1.
const size_t   kPool = 2 * kTileJpegPoolBytes;
#else
const size_t   kPool = kTileJpegPoolBytes;
#endif

struct Src { const uint8_t* b; size_t n, pos; };
uint32_t srcIn(void* dev, uint8_t* out, uint32_t n) {
  Src* s = (Src*)dev;
  const size_t k = n < s->n - s->pos ? n : s->n - s->pos;
  if (out) memcpy(out, s->b + s->pos, k);
  s->pos += k;
  return (uint32_t)k;
}
uint32_t sinkOut(void*, void*, JRECT* r) { return r->left <= r->right && r->top <= r->bottom; }

// The bare decoder, no validation. `junk` fills the decoder object first, as
// an uninitialised stack variable would. The pool is zeroed: a runaway table
// loop must be stopped by the decoder, not by a stale byte that happens to be
// an invalid table id (ASan's 0xBE malloc fill did exactly that).
// *poolLeft: what prepare() left unallocated, to see what it parsed.
int rawDecode(const Bytes& b, bool junk = false, size_t* poolLeft = nullptr) {
  arJdec jd;
  memset(&jd, junk ? 0xA5 : 0, sizeof(jd));
  void* pool = calloc(1, kPool);
  Src s = {b.data(), b.size(), 0};
  JRESULT r = ar_jd_prepare(&jd, srcIn, pool, (uint_fast16_t)kPool, &s);
  if (poolLeft) *poolLeft = jd.sz_pool;
  if (r == JDR_OK) r = ar_jd_decomp(&jd, sinkOut, 0);
  free(pool);
  return (int)r;
}
// One input through both paths. Returns false if the device path wrote
// outside its slot. ASan/UBSan abort on anything worse.
bool tileJpegFuzzOne(const uint8_t* data, size_t size) {
  const size_t stride = kEdge;
  std::vector<uint16_t> m(kGuard + (size_t)kEdge * kEdge + kGuard, kCanary);
  void* pool = malloc(kPool);
  tileDecodeJpeg(data, size, 80 * 1024, kEdge, m.data() + kGuard, stride, pool, kPool, nullptr,
                 nullptr);
  free(pool);
  bool ok = true;
  for (size_t i = 0; i < kGuard; i++)
    ok = ok && m[i] == kCanary && m[m.size() - 1 - i] == kCanary;
  rawDecode(Bytes(data, data + size));
  return ok;
}

}  // namespace

#ifdef AR_LIBFUZZER
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (!tileJpegFuzzOne(data, size)) abort();
  return 0;
}
#else
namespace {
const size_t kInbuf = 512, kQt = 256;      // the pool's first allocations

size_t segLen(const Bytes& b, size_t off) { return ((size_t)b[off + 2] << 8) | b[off + 3]; }

Bytes mutate(const Bytes& seed, std::mt19937& rng) {
  Bytes b = seed;
  const int ops = 1 + (int)(rng() % 4);
  for (int k = 0; k < ops && !b.empty(); k++) {
    const size_t at = rng() % b.size();
    switch (rng() % 7) {
      case 0: b[at] ^= (uint8_t)(1u << (rng() % 8)); break;
      case 1: b[at] = (uint8_t)rng(); break;
      case 2: b[at] = (rng() & 1) ? 0xFF : 0x00; break;
      case 3: b.resize(at); break;
      case 4: b.insert(b.begin() + (long)at, 0xFF); break;
      case 5: {                                  // a length field near a marker
        for (size_t p = at; p + 3 < b.size(); p++) {
          if (b[p] == 0xFF && b[p + 1] != 0x00 && b[p + 1] != 0xFF) {
            const uint16_t v = (uint16_t)rng();
            b[p + 2] = (uint8_t)(v >> 8);
            b[p + 3] = (uint8_t)v;
            break;
          }
        }
        break;
      }
      default: {                                 // duplicate a slice
        const size_t n = 1 + rng() % 64;
        if (at + n <= b.size()) b.insert(b.begin() + (long)(rng() % b.size()),
                                         b.begin() + (long)at, b.begin() + (long)(at + n));
        break;
      }
    }
  }
  return b;
}

std::vector<Bytes> seeds() {
  std::vector<Bytes> v;
  JpegSpec a;
  v.push_back(jpegBuild(a));
  JpegSpec t;
  t.texture = true;
  t.ySamp = 0x22;
  v.push_back(jpegBuild(t));
  JpegSpec r;
  r.dri = 5;
  r.ySamp = 0x21;
  r.texture = true;
  v.push_back(jpegBuild(r));
  JpegSpec g;
  g.comps = 1;
  g.texture = true;
  v.push_back(jpegBuild(g));
  JpegSpec o;
  o.acOverflow = true;
  v.push_back(jpegBuild(o));
  return v;
}
}  // namespace


// Patch 4: a DQT whose length is not a whole number of 65-byte tables. The
// stock loop steps 65 bytes at a time until it lands exactly on the end,
// which it never does: it reads stale input-buffer and pool bytes as more
// tables, allocating 256 B for each, until one has a bad id or the pool is
// gone (here: 8 phantom tables). Contained -- its read pointer can never
// overtake its own allocations -- but every one of those tables is garbage.
// Refused now, before anything is allocated for the segment.
TEST(tjpgd_dqt_length_not_whole_tables) {
  Bytes b = jpegBuild(JpegSpec());
  const size_t q = jpegb::jpegSegment(b, 0xDB);
  b.insert(b.begin() + (long)(q + 2 + segLen(b, q)), 0x01);
  jpegb::setLen(b, q, (uint16_t)(segLen(b, q) + 1));
  size_t left = 0;
  CHECK_EQ(rawDecode(b, false, &left), (int)JDR_FMT1);
  CHECK_EQ(left, kTileJpegPoolBytes - kInbuf);
  Bytes e = jpegBuild(JpegSpec());
  const size_t q0 = jpegb::jpegSegment(e, 0xDB);
  e.erase(e.begin() + (long)q0 + 4, e.begin() + (long)(q0 + 2 + segLen(e, q0)));
  jpegb::setLen(e, q0, 2);                      // empty DQT
  CHECK_EQ(rawDecode(e), (int)JDR_FMT1);
}

// Patch 5: DHT counts that add up to more symbols than the segment holds.
// The stock code copies them from past the segment and then keeps parsing
// "tables" from whatever follows, with a negative remaining length. Refused
// now once the counts are read: only the 16-byte count table is allocated.
TEST(tjpgd_dht_counts_overrun_segment) {
  Bytes b = jpegBuild(JpegSpec());
  const size_t h = jpegb::jpegSegment(b, 0xC4);
  b[h + 4 + 1 + 15] = 200;                      // 16-bit codes: 200 more symbols
  size_t left = 0;
  CHECK_EQ(rawDecode(b, false, &left), (int)JDR_FMT1);
  CHECK_EQ(left, kTileJpegPoolBytes - kInbuf - 2 * kQt - 16);
  Bytes c = jpegBuild(JpegSpec());
  const size_t h2 = jpegb::jpegSegment(c, 0xC4);
  jpegb::setLen(c, h2, 2 + 10);                 // shorter than one table header
  CHECK(rawDecode(c) != JDR_OK);
}

// Patch 6: a DC symbol is a bit COUNT, used as bitext(n) and 1 << (n - 1).
// A table that maps a code to 40 shifts a 32-bit int by 40.
TEST(tjpgd_dc_category_out_of_range) {
  Bytes b = jpegBuild(JpegSpec());              // flat 128: every DC is category 0
  const size_t h = jpegb::jpegSegment(b, 0xC4);
  b[h + 4 + 17] = 40;                           // ...whose code now decodes to 40
  CHECK_EQ(rawDecode(b), (int)JDR_FMT1);
}

// Patch 7: R0.01c's prepare leaves the table pointers as it found them (the
// clearing is commented out), so a file without chroma tables passes the SOS
// check on a stack-garbage object and the decoder follows wild pointers.
TEST(tjpgd_state_cleared_by_prepare) {
  Bytes b = jpegBuild(JpegSpec());
  const size_t h = jpegb::jpegSegment(b, 0xC4, 3);
  b.erase(b.begin() + (long)h, b.begin() + (long)(h + 2 + segLen(b, h)));
  CHECK_EQ(rawDecode(b, true), (int)JDR_FMT1);
  CHECK_EQ(rawDecode(jpegBuild(JpegSpec()), true), (int)JDR_OK);
}

// Patches 1 and 3 through the bare decoder too.
TEST(tjpgd_ac_overflow_and_boundary_scan_raw) {
  JpegSpec o;
  o.acOverflow = true;
  CHECK_EQ(rawDecode(jpegBuild(o)), (int)JDR_FMT1);
  Bytes b = jpegBuild(JpegSpec());
  const size_t sos = jpegb::jpegSegment(b, 0xDA);
  const size_t pad = 1024 - (sos + 2 + segLen(b, sos)) - 4;
  Bytes com = {0xFF, 0xFE, (uint8_t)((pad + 2) >> 8), (uint8_t)(pad + 2)};
  com.resize(4 + pad, 'p');
  b.insert(b.begin() + 2, com.begin(), com.end());
  CHECK_EQ(rawDecode(b), (int)JDR_OK);
}

// Patch 8: the largest coefficients a baseline file can carry (AC size 10,
// +-1023) against the largest quantiser (255). Stock code formed
// 1023 x 255 x 11,362 = 2.96e9 in an int32 -- signed overflow before the IDCT
// even ran -- and with every coefficient that large the IDCT's own row pass
// overflowed as well. jpeg_check admits all of these: they are legal JPEG.
// The first n AC coefficients, at +-v.
std::vector<std::pair<int, int>> manyAc(int v, bool alternate, int n) {
  std::vector<std::pair<int, int>> ac;
  for (int z = 1; z <= n; z++) ac.push_back({z, (alternate && (z & 1)) ? -v : v});
  return ac;
}
TEST(tjpgd_extreme_coefficients_are_defined_arithmetic) {
  JpegSpec one;
  one.qval = 255;
  one.yAc = {{1, 1023}};
  JpegSpec all;
  all.qval = 255;
  all.yAc = manyAc(1023, false, 63);
  all.yAcBlocks = 64;                            // 63 x 26 bits a block: inside the 80 KB cap
  JpegSpec alt = all;
  alt.yAc = manyAc(1023, true, 63);
  JpegSpec mid;                                  // every coefficient under the bound
  mid.qval = 60;
  mid.yAc = manyAc(1023, false, 63);
  mid.yAcBlocks = 64;
  for (const JpegSpec* s : {&one, &all, &alt, &mid}) {
    const Bytes b = jpegBuild(*s);
    CHECK_EQ((int)jpegCheck(b.data(), b.size(), kEdge, kEdge, 80 * 1024, nullptr), (int)JPG_OK);
    CHECK_EQ(rawDecode(b), (int)JDR_OK);
    CHECK(tileJpegFuzzOne(b.data(), b.size()));
  }
}

// The pool's worst case, measured rather than summed: what prepare() takes
// for the two largest files jpeg_check admits (tile_decode.h's comment). It
// allocates every table, the work buffer and the MCU buffer before the scan,
// so this is all the decoder ever draws. Four quantisers in both; colour
// 4:2:0 must carry exactly the four standard tables, grey can spend its four
// on one DC and three repeated 162-symbol AC tables.
// Adds quantisers `from`..3 (the builder emits 0, and 1 for colour).
Bytes withQuantisers(Bytes b, uint8_t from) {
  for (uint8_t id = from; id <= 3; id++) {
    Bytes q = {0xFF, 0xDB, 0x00, 67, id};
    q.resize(4 + 65, 1);
    b.insert(b.begin() + (long)jpegb::jpegSegment(b, 0xC0), q.begin(), q.end());
  }
  return b;
}
TEST(tjpgd_pool_worst_case_is_what_the_header_says) {
  JpegSpec c;
  c.ySamp = 0x22;
  Bytes colour = jpegBuild(c);
  colour = withQuantisers(colour, 2);
  JpegSpec g;
  g.comps = 1;
  Bytes grey = withQuantisers(jpegBuild(g), 1);
  const size_t dht = jpegb::jpegSegment(grey, 0xC4);
  const size_t ac = dht + 2 + segLen(grey, dht);         // the second DHT: AC table 0
  const Bytes acSeg(grey.begin() + (long)ac, grey.begin() + (long)(ac + 2 + segLen(grey, ac)));
  for (int k = 0; k < 2; k++) grey.insert(grey.begin() + (long)ac, acSeg.begin(), acSeg.end());
  size_t left = 0;
  for (const Bytes* b : {&colour, &grey})
    CHECK_EQ((int)jpegCheck(b->data(), b->size(), kEdge, kEdge, 80 * 1024, nullptr),
             (int)JPG_OK);
  CHECK_EQ(rawDecode(colour, false, &left), (int)JDR_OK);
  CHECK_EQ(kTileJpegPoolBytes - left, (size_t)3992);   // 512 + 1,024 + 1,112 + 1,344
  CHECK_EQ(rawDecode(grey, false, &left), (int)JDR_OK);
  CHECK_EQ(kTileJpegPoolBytes - left, (size_t)3740);   // 512 + 1,024 + 1,564 + 640
  // A fifth Huffman table is refused, so neither can grow.
  grey.insert(grey.begin() + (long)ac, acSeg.begin(), acSeg.end());
  CHECK(jpegCheck(grey.data(), grey.size(), kEdge, kEdge, 80 * 1024, nullptr) != JPG_OK);
}

// Patch 9: a frame whose width is not a whole number of MCUs makes the
// decoder squeeze each MCU's rows left inside its own work buffer -- the
// source and destination overlap whenever the kept width exceeds the cut
// (here 268 = 16 x 16 + 12: rows of 12 px moved by 16 px). Stock code did it
// with memcpy, which is undefined on overlap (ASan: memcpy-param-overlap).
// jpeg_check refuses any frame but edge x edge and tileDecodeJpeg refuses an
// edge that is not a multiple of 16, so the device never takes this path;
// the decoder must still be right on its own. The security review's repro.
TEST(tjpgd_partial_mcu_squeeze_is_an_overlapping_move) {
  for (uint8_t samp : {(uint8_t)0x22, (uint8_t)0x21, (uint8_t)0x11}) {
    JpegSpec s;
    s.w = 268;
    s.h = 256;
    s.ySamp = samp;
    s.texture = true;
    const Bytes b = jpegBuild(s);
    CHECK_EQ((int)jpegCheck(b.data(), b.size(), kEdge, kEdge, 80 * 1024, nullptr),
             (int)JPG_BAD_DIMS);
    CHECK_EQ(rawDecode(b), (int)JDR_OK);
  }
}

TEST(tile_jpeg_seeded_fuzz) {
  std::mt19937 rng(0x7A11E5u);
  const std::vector<Bytes> s = seeds();
  int escapes = 0, ran = 0;
  for (const Bytes& seed : s) escapes += !tileJpegFuzzOne(seed.data(), seed.size());
  for (int i = 0; i < 6000; i++) {
    const Bytes m = mutate(s[(size_t)i % s.size()], rng);
    escapes += !tileJpegFuzzOne(m.data(), m.size());
    ran++;
  }
  std::printf("    tile JPEG fuzz: %d mutants, %d slot escapes\n", ran, escapes);
  CHECK_EQ(escapes, 0);
}
#endif
