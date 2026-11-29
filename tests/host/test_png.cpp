// Host tests for logic/png_check (B1, security review S2) and logic/crc32.
#include <vector>
#include "minitest.h"
#include "logic/crc32.h"
#include "logic/png_check.h"

// The reviewer's 68-byte proof of concept (scratch/security/png/wrap.png,
// private working notes, not published; the bytes are these):
// IHDR width 0x40000001, height 1, RGBA8. Under ASan with a 32-bit size_t it
// is a heap-buffer-overflow READ in lgfx_pngle's make_pixels().
static const uint8_t kWrap[68] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x40, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
    0x00, 0xa2, 0x98, 0x55, 0x22, 0x00, 0x00, 0x00, 0x0b, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9c, 0x63, 0x70, 0x04, 0x02, 0x00, 0x02, 0x8f, 0x01, 0x05, 0xaa, 0x77, 0x1d, 0x82,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

// The reviewer's good.png: 4x4 RGBA8 that the decoder renders correctly.
static const uint8_t kGood[72] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x08, 0x06, 0x00, 0x00,
    0x00, 0xa9, 0xf1, 0x9e, 0x7e, 0x00, 0x00, 0x00, 0x0f, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9c, 0x63, 0x68, 0x40, 0x03, 0x0c, 0xa4, 0x0b, 0x00, 0x00, 0x40, 0x80, 0x20, 0x01,
    0xca, 0x81, 0x76, 0xbb, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42,
    0x60, 0x82};

typedef std::vector<uint8_t> Bytes;

static void put32(Bytes& b, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(v >> s));
}
static void chunk(Bytes& b, const char* type, const Bytes& data) {
  put32(b, (uint32_t)data.size());
  Bytes td(type, type + 4);
  td.insert(td.end(), data.begin(), data.end());
  b.insert(b.end(), td.begin(), td.end());
  put32(b, crc32Update(0, td.data(), td.size()));
}
static Bytes ihdr(uint32_t w, uint32_t h, uint8_t depth, uint8_t ct, uint8_t il = 0,
                  uint8_t comp = 0, uint8_t filt = 0) {
  Bytes d;
  put32(d, w);
  put32(d, h);
  d.push_back(depth); d.push_back(ct); d.push_back(comp); d.push_back(filt); d.push_back(il);
  return d;
}
// Signature + IHDR + one (fake) IDAT + IEND. pngCheck never inflates, so the
// IDAT payload only has to be a well-formed chunk.
static Bytes makePng(const Bytes& hdr) {
  Bytes b = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  chunk(b, "IHDR", hdr);
  chunk(b, "IDAT", Bytes{0x78, 0x9c, 0x63, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01});
  chunk(b, "IEND", Bytes{});
  return b;
}
static PngCheck check(const Bytes& b, uint32_t maxW = 256, uint32_t maxH = 256) {
  return pngCheck(b.data(), b.size(), maxW, maxH, nullptr);
}

TEST(crc32_known_vector) {
  const uint8_t s[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK_EQ(crc32Update(0, s, sizeof(s)), 0xCBF43926u);
  // Incremental == one shot.
  CHECK_EQ(crc32Update(crc32Update(0, s, 4), s + 4, 5), 0xCBF43926u);
  CHECK_EQ(crc32Update(0, s, 0), 0u);
}

TEST(png_wrap_vector_rejected) {
  // The 68-byte S2 proof of concept must never reach drawPng().
  CHECK_EQ((int)pngCheck(kWrap, sizeof(kWrap), 256, 256, nullptr), (int)PNG_BAD_DIMS);
  CHECK_EQ((int)pngCheck(kWrap, sizeof(kWrap), 512, 512, nullptr), (int)PNG_BAD_DIMS);
  // Even with no caller bound at all the 64-bit stride check catches it.
  CHECK_EQ((int)pngCheck(kWrap, sizeof(kWrap), 0xFFFFFFFFu, 0xFFFFFFFFu, nullptr),
           (int)PNG_BAD_STRIDE);
}

TEST(png_good_accepted_with_info) {
  PngInfo info = {};
  CHECK_EQ((int)pngCheck(kGood, sizeof(kGood), 256, 256, &info), (int)PNG_OK);
  CHECK_EQ(info.width, 4u);
  CHECK_EQ(info.height, 4u);
  CHECK_EQ((int)info.depth, 8);
  CHECK_EQ((int)info.colorType, 6);
  CHECK_EQ((int)info.interlace, 0);
}

TEST(png_real_formats_accepted) {
  // CARTO dark_nolabels tile: 256x256, palette, depth 4.
  CHECK_EQ((int)check(makePng(ihdr(256, 256, 4, 3))), (int)PNG_OK);
  // Logo pack: 90x90 RGBA8, checked against the 512 logo bound.
  CHECK_EQ((int)check(makePng(ihdr(90, 90, 8, 6)), 512, 512), (int)PNG_OK);
  // Every legal depth for every colour type, plus Adam7.
  const struct { uint8_t ct; uint8_t depths[5]; int n; } legal[] = {
      {0, {1, 2, 4, 8, 16}, 5}, {2, {8, 16}, 2}, {3, {1, 2, 4, 8}, 4},
      {4, {8, 16}, 2},          {6, {8, 16}, 2}};
  for (const auto& l : legal)
    for (int i = 0; i < l.n; i++) {
      CHECK_EQ((int)check(makePng(ihdr(16, 16, l.depths[i], l.ct))), (int)PNG_OK);
      CHECK_EQ((int)check(makePng(ihdr(16, 16, l.depths[i], l.ct, 1))), (int)PNG_OK);
    }
}

TEST(png_dimensions_bounded) {
  CHECK_EQ((int)check(makePng(ihdr(257, 256, 8, 6))), (int)PNG_BAD_DIMS);
  CHECK_EQ((int)check(makePng(ihdr(256, 257, 8, 6))), (int)PNG_BAD_DIMS);
  CHECK_EQ((int)check(makePng(ihdr(0, 16, 8, 6))), (int)PNG_BAD_DIMS);
  CHECK_EQ((int)check(makePng(ihdr(16, 0, 8, 6))), (int)PNG_BAD_DIMS);
  CHECK_EQ((int)check(makePng(ihdr(513, 90, 8, 6)), 512, 512), (int)PNG_BAD_DIMS);
  // PNG caps dimensions at 2^31-1; a top-bit width is malformed whatever the bound.
  CHECK_EQ((int)check(makePng(ihdr(0x80000000u, 1, 8, 6)), 0xFFFFFFFFu, 0xFFFFFFFFu),
           (int)PNG_BAD_DIMS);
}

TEST(png_illegal_formats_rejected) {
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 8, 1))), (int)PNG_BAD_FORMAT);   // ct 1
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 8, 5))), (int)PNG_BAD_FORMAT);   // ct 5
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 8, 7))), (int)PNG_BAD_FORMAT);
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 4, 2))), (int)PNG_BAD_FORMAT);   // RGB4
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 16, 3))), (int)PNG_BAD_FORMAT);  // pal16
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 3, 0))), (int)PNG_BAD_FORMAT);
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 0, 0))), (int)PNG_BAD_FORMAT);
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 8, 6, 2))), (int)PNG_BAD_FORMAT);  // interlace 2
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 8, 6, 0, 1))), (int)PNG_BAD_FORMAT);
  CHECK_EQ((int)check(makePng(ihdr(16, 16, 8, 6, 0, 0, 1))), (int)PNG_BAD_FORMAT);
}

TEST(png_structure_rejected) {
  Bytes good = makePng(ihdr(16, 16, 8, 6));
  CHECK_EQ((int)pngCheck(good.data(), 0, 256, 256, nullptr), (int)PNG_TOO_SHORT);
  CHECK_EQ((int)pngCheck(good.data(), 20, 256, 256, nullptr), (int)PNG_TOO_SHORT);

  Bytes sig = good;
  sig[1] = 'Q';
  CHECK_EQ((int)check(sig), (int)PNG_BAD_SIG);

  // An HTML error page served with 200 (captive portal, proxy, attacker).
  const char* html = "<html><body>Sign in to continue to the network</body></html>";
  Bytes page(html, html + strlen(html));
  CHECK_EQ((int)check(page), (int)PNG_BAD_SIG);

  // First chunk not IHDR / wrong IHDR length.
  Bytes noIhdr = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  chunk(noIhdr, "tEXt", Bytes(13, 'a'));
  chunk(noIhdr, "IHDR", ihdr(16, 16, 8, 6));
  chunk(noIhdr, "IEND", Bytes{});
  CHECK_EQ((int)check(noIhdr), (int)PNG_NO_IHDR);
  Bytes longIhdr = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  Bytes h14 = ihdr(16, 16, 8, 6);
  h14.push_back(0);
  chunk(longIhdr, "IHDR", h14);
  chunk(longIhdr, "IEND", Bytes{});
  CHECK_EQ((int)check(longIhdr), (int)PNG_NO_IHDR);

  // Corrupted IHDR CRC (one bit in the width) -> the header is not trusted.
  Bytes crc = good;
  crc[19] ^= 0x01;
  CHECK_EQ((int)check(crc), (int)PNG_BAD_CHUNK);

  // A second IHDR later in the stream.
  Bytes dup = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  chunk(dup, "IHDR", ihdr(16, 16, 8, 6));
  chunk(dup, "IHDR", ihdr(0x40000001u, 1, 8, 6));
  chunk(dup, "IEND", Bytes{});
  CHECK_EQ((int)check(dup), (int)PNG_BAD_CHUNK);

  // Chunk type must be four ASCII letters.
  Bytes badType = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  chunk(badType, "IHDR", ihdr(16, 16, 8, 6));
  chunk(badType, "ID@T", Bytes{1, 2, 3});
  chunk(badType, "IEND", Bytes{});
  CHECK_EQ((int)check(badType), (int)PNG_BAD_CHUNK);

  // IEND must be empty.
  Bytes fatEnd = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  chunk(fatEnd, "IHDR", ihdr(16, 16, 8, 6));
  chunk(fatEnd, "IEND", Bytes{1});
  CHECK_EQ((int)check(fatEnd), (int)PNG_BAD_CHUNK);
}

TEST(png_truncation_rejected) {
  Bytes good = makePng(ihdr(16, 16, 8, 6));
  CHECK_EQ((int)check(good), (int)PNG_OK);
  // Every proper prefix past the header is a short read and must be refused:
  // a logo fetch that stalled mid-body used to decode into a white chip.
  // Below the smallest possible PNG (sig + IHDR + IEND = 45 B) it is
  // too-short; above it, truncated.
  for (size_t n = 8; n < good.size(); n++) {
    const PngCheck r = pngCheck(good.data(), n, 256, 256, nullptr);
    CHECK_EQ((int)r, (int)(n < 45 ? PNG_TOO_SHORT : PNG_TRUNCATED));
  }
  // A chunk length that points past the buffer (or is absurd).
  Bytes lie = good;
  lie[33] = 0x7F;  // IDAT length high byte
  CHECK_EQ((int)check(lie), (int)PNG_TRUNCATED);
  lie[33] = 0xFF;
  CHECK_EQ((int)check(lie), (int)PNG_TRUNCATED);
  // Bytes after IEND are tolerated (the decoder stops at IEND).
  Bytes tail = good;
  tail.push_back(0);
  CHECK_EQ((int)check(tail), (int)PNG_OK);
}

TEST(png_check_names) {
  CHECK(strcmp(pngCheckName(PNG_OK), "ok") == 0);
  CHECK(strcmp(pngCheckName(PNG_BAD_DIMS), "bad-dims") == 0);
  CHECK(strcmp(pngCheckName(PNG_TRUNCATED), "truncated") == 0);
  const PngCheck all[] = {PNG_TOO_SHORT, PNG_BAD_SIG,    PNG_NO_IHDR,   PNG_BAD_FORMAT,
                          PNG_BAD_STRIDE, PNG_BAD_CHUNK};
  for (PngCheck r : all) CHECK(strcmp(pngCheckName(r), "ok") != 0);
  CHECK(strcmp(pngCheckName((PngCheck)200), "?") == 0);
}
