// Host tests for logic/tile_guard: a mosaic that is a provider's stand-in is
// refused before it is stitched or cached.
//
// Esri World Dark Gray Base, measured (open water and polar/ocean probes,
// never anyone's home):
//   - open water at z9-z11 is one 2,419-byte JPEG, crc32 c8a3dcd9, a single
//     colour (35,34,39) -- luma 32 as the resampler reads it;
//   - past its coverage (z11 at Point Nemo, z12+ over deep ocean, z17 in
//     London) it serves HTTP 200 and one 2,521-byte "Map data not yet
//     available" JPEG, crc32 c0d6b6be, light grey with white text: mean
//     luma 204.7, minimum 102. Real tiles average 65-76.
// The zooms the scope uses (6-9) never reach the stand-in today; the rule is
// for the day coverage or the zoom choice changes.
#include <stdint.h>
#include <string.h>
#include <vector>
#include "minitest.h"
#include "config.h"
#include "logic/tile_guard.h"

namespace {
const uint16_t kEdge = 256;
const size_t   kStride = 3 * kEdge;
// swap565 greys, worked by hand: (64,64,64) packs to RGB565 0x4208 and reads
// back as 64; (72,72,72) is 0x4A49 -> 72; Esri water (35,34,39) is 0x2104
// -> 32,32,32 -> 32; (204,204,204) is 0xCE79 -> 200,204,200 -> 202.
const uint16_t kGrey64 = 0x0842, kGrey72 = 0x494A, kWater = 0x0421, kStandIn = 0x79CE;
const uint16_t kWhite = 0xFFFF;                 // reads as 250

struct Mosaic {
  std::vector<uint16_t> px = std::vector<uint16_t>(kStride * kEdge, kWhite);
  uint16_t* slot(int gx) { return &px[(size_t)gx * kEdge]; }
  void fill(int gx, uint16_t a, uint16_t b) {   // a and b in alternate columns
    for (size_t y = 0; y < kEdge; y++)
      for (size_t x = 0; x < kEdge; x++) slot(gx)[y * kStride + x] = (x & 1) ? b : a;
  }
};

const uint32_t kEsriWaterCrc = 0xC8A3DCD9u, kEsriStandInCrc = 0xC0D6B6BEu;
}  // namespace

TEST(tile_slot_stats_measure_only_the_slot) {
  Mosaic m;                                     // every other slot is white
  m.fill(1, kWater, kWater);
  TileStats s = tileSlotStats(m.slot(1), kStride, kEdge);
  CHECK(s.flat);
  CHECK_EQ((int)s.meanLuma, 32);
  m.fill(1, kGrey64, kGrey72);                  // land: (64 + 72) / 2
  s = tileSlotStats(m.slot(1), kStride, kEdge);
  CHECK(!s.flat);
  CHECK_EQ((int)s.meanLuma, 68);
  m.fill(1, kStandIn, kWhite);                  // grey with white text: (202 + 250) / 2
  s = tileSlotStats(m.slot(1), kStride, kEdge);
  CHECK(!s.flat);
  CHECK_EQ((int)s.meanLuma, 226);
  // One pixel of coastline in the last corner breaks flatness.
  m.fill(1, kWater, kWater);
  m.slot(1)[(kEdge - 1) * kStride + kEdge - 1] = kGrey64;
  CHECK(!tileSlotStats(m.slot(1), kStride, kEdge).flat);
  m.slot(1)[(kEdge - 1) * kStride + kEdge - 1] = kWater;
  m.slot(1)[0] = kGrey64;
  CHECK(!tileSlotStats(m.slot(1), kStride, kEdge).flat);
  // Nothing measured is neither flat nor bright.
  s = tileSlotStats(nullptr, kStride, kEdge);
  CHECK(!s.flat);
  CHECK_EQ((int)s.meanLuma, 0);
  s = tileSlotStats(m.slot(1), kStride, 0);
  CHECK(!s.flat);
  // A 1-pixel tile is trivially flat.
  CHECK(tileSlotStats(m.slot(1), kStride, 1).flat);
}

TEST(mosaic_real_tiles_pass) {
  MosaicGuard g;
  mosaicGuardInit(g, AR_TILE_NODATA_LUMA);
  for (uint32_t i = 0; i < 15; i++) CHECK(mosaicGuardAdd(g, 0x1000u + i, TileStats{false, 68}));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
}

// The stand-in stops the mosaic at the first one: the other tiles would cost
// a TLS round trip each, and a map with a hole of light grey is no map.
TEST(mosaic_esri_stand_in_refused_at_first_tile) {
  MosaicGuard g;
  mosaicGuardInit(g, AR_TILE_NODATA_LUMA);
  CHECK(mosaicGuardAdd(g, 0x1234u, TileStats{false, 70}));
  CHECK(!mosaicGuardAdd(g, kEsriStandInCrc, TileStats{false, 204}));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_PLACEHOLDER);
  CHECK(!mosaicGuardAdd(g, 0x5678u, TileStats{false, 70}));   // stays refused
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_PLACEHOLDER);
  MosaicGuard first;
  mosaicGuardInit(first, AR_TILE_NODATA_LUMA);
  CHECK(!mosaicGuardAdd(first, kEsriStandInCrc, TileStats{false, 204}));
  CHECK_EQ((int)mosaicGuardVerdict(first), (int)TILEG_PLACEHOLDER);
}

// The threshold sits between the brightest real tile (76) and the stand-in's
// mean (204.7). A flat bright tile is no more water than a textured one.
TEST(mosaic_no_data_threshold) {
  CHECK(AR_TILE_NODATA_LUMA > 76 + 40);
  CHECK(AR_TILE_NODATA_LUMA < 204 - 20);
  MosaicGuard g;
  mosaicGuardInit(g, 160);
  CHECK(mosaicGuardAdd(g, 1u, TileStats{false, 159}));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
  CHECK(!mosaicGuardAdd(g, 2u, TileStats{false, 160}));
  MosaicGuard f;
  mosaicGuardInit(f, 160);
  CHECK(!mosaicGuardAdd(f, 3u, TileStats{true, 250}));
  CHECK_EQ((int)mosaicGuardVerdict(f), (int)TILEG_PLACEHOLDER);
  // Above 255 the rule is off (a light provider would need another tell).
  MosaicGuard off;
  mosaicGuardInit(off, 256);
  CHECK(mosaicGuardAdd(off, 4u, TileStats{false, 255}));
  CHECK_EQ((int)mosaicGuardVerdict(off), (int)TILEG_OK);
}

TEST(mosaic_identical_tiles_rejected) {
  // Any provider's placeholder that is dark enough to pass the luma rule but
  // repeats across the whole mosaic is still not a map.
  MosaicGuard g;
  mosaicGuardInit(g, AR_TILE_NODATA_LUMA);
  for (int i = 0; i < 15; i++) CHECK(mosaicGuardAdd(g, 0xCC3F3136u, TileStats{false, 60}));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_IDENTICAL);
  // One differing tile anywhere makes it a real mosaic.
  MosaicGuard h;
  mosaicGuardInit(h, AR_TILE_NODATA_LUMA);
  for (int i = 0; i < 14; i++) mosaicGuardAdd(h, 0xCC3F3136u, TileStats{false, 60});
  mosaicGuardAdd(h, 0x12345678u, TileStats{false, 60});
  CHECK_EQ((int)mosaicGuardVerdict(h), (int)TILEG_OK);
}

// R2-C3, now with Esri's own water tile: a receiver at sea gets fifteen
// byte-identical flat tiles, and that is a real (empty) map.
TEST(mosaic_flat_identical_tiles_are_open_water) {
  MosaicGuard g;
  mosaicGuardInit(g, AR_TILE_NODATA_LUMA);
  for (int i = 0; i < 15; i++) CHECK(mosaicGuardAdd(g, kEsriWaterCrc, TileStats{true, 32}));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
  MosaicGuard h;                                 // not flat: still refused
  mosaicGuardInit(h, AR_TILE_NODATA_LUMA);
  for (int i = 0; i < 15; i++) mosaicGuardAdd(h, kEsriWaterCrc, TileStats{false, 32});
  CHECK_EQ((int)mosaicGuardVerdict(h), (int)TILEG_IDENTICAL);
}

TEST(mosaic_degenerate_counts) {
  MosaicGuard g;
  mosaicGuardInit(g, AR_TILE_NODATA_LUMA);
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_EMPTY);      // nothing fetched
  mosaicGuardAdd(g, 7u, TileStats{false, 60});
  // A single tile cannot be compared with anything (the polar rows can leave
  // just one row); it is not evidence either way.
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
  CHECK(strcmp(tileGuardName(TILEG_PLACEHOLDER), "provider_placeholder") == 0);
  CHECK(strcmp(tileGuardName(TILEG_IDENTICAL), "identical_tiles") == 0);
  CHECK(strcmp(tileGuardName(TILEG_OK), "ok") == 0);
  CHECK(strcmp(tileGuardName(TILEG_EMPTY), "no_tiles") == 0);
  CHECK(strcmp(tileGuardName((TileGuard)99), "?") == 0);
}
