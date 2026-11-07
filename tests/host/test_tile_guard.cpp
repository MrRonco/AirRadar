// Host tests for logic/tile_guard (B12): the keyless CARTO endpoint now
// answers every z/x/y with HTTP 200 and the same valid 256x256 PNG, an
// "API KEY REQUIRED" placeholder with ETag "wm-...". It passes the signature
// and IHDR checks, so v7.3.0 before this fix would stitch, tint and cache it.
#include <stdint.h>
#include <string.h>
#include "minitest.h"
#include "logic/tile_guard.h"
#include "logic/crc32.h"

static uint32_t hashOf(const char* s) {
  return crc32Update(0, (const uint8_t*)s, strlen(s));
}

TEST(tile_etag_placeholder_forms) {
  CHECK(tileEtagIsPlaceholder("\"wm-da89c20e77c1-dark\""));
  CHECK(tileEtagIsPlaceholder("W/\"wm-da89c20e77c1-dark\""));   // weak form
  CHECK(tileEtagIsPlaceholder("wm-abc"));                        // unquoted
  CHECK(tileEtagIsPlaceholder("\"WM-abc\""));                    // header case
  CHECK(!tileEtagIsPlaceholder("\"5f2a-61b3c\""));
  CHECK(!tileEtagIsPlaceholder("\"w\""));
  CHECK(!tileEtagIsPlaceholder(""));
  CHECK(!tileEtagIsPlaceholder(nullptr));
}

TEST(mosaic_real_tiles_pass) {
  MosaicGuard g;
  mosaicGuardInit(g);
  const char* tiles[] = {"land-a", "land-b", "water", "water", "coast"};
  for (const char* t : tiles) CHECK(mosaicGuardAdd(g, hashOf(t), "\"abc-123\"", false));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
}

TEST(mosaic_placeholder_etag_rejected_at_first_tile) {
  MosaicGuard g;
  mosaicGuardInit(g);
  CHECK(mosaicGuardAdd(g, hashOf("a"), "\"abc\"", false));
  // false = stop fetching now: 14 more TLS fetches would only fetch the same.
  CHECK(!mosaicGuardAdd(g, hashOf("b"), "\"wm-da89c20e77c1-dark\"", false));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_PLACEHOLDER);
  CHECK(!mosaicGuardAdd(g, hashOf("c"), "\"abc\"", false));   // stays rejected
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_PLACEHOLDER);
}

TEST(mosaic_identical_tiles_rejected) {
  // The same placeholder without the tell-tale ETag (a proxy may strip it).
  MosaicGuard g;
  mosaicGuardInit(g);
  for (int i = 0; i < 15; i++) CHECK(mosaicGuardAdd(g, 0xCC3F3136u, nullptr, false));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_IDENTICAL);
  // One differing tile anywhere makes it a real mosaic.
  MosaicGuard h;
  mosaicGuardInit(h);
  for (int i = 0; i < 14; i++) mosaicGuardAdd(h, 0xCC3F3136u, nullptr, false);
  mosaicGuardAdd(h, 0x12345678u, nullptr, false);
  CHECK_EQ((int)mosaicGuardVerdict(h), (int)TILEG_OK);
}

TEST(mosaic_degenerate_counts) {
  MosaicGuard g;
  mosaicGuardInit(g);
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_EMPTY);      // nothing fetched
  mosaicGuardAdd(g, 7u, "", false);
  // A single tile cannot be compared with anything (the polar rows can leave
  // just one row); it is not evidence either way.
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
  CHECK(strcmp(tileGuardName(TILEG_PLACEHOLDER), "provider_placeholder") == 0);
  // R2-C3: its own token. Identical tiles are a SUSPICION, not the provider's
  // own mark, and /metrics should not claim more than the device knows.
  CHECK(strcmp(tileGuardName(TILEG_IDENTICAL), "identical_tiles") == 0);
  CHECK(strcmp(tileGuardName(TILEG_OK), "ok") == 0);
  CHECK(strcmp(tileGuardName(TILEG_EMPTY), "no_tiles") == 0);
  CHECK(strcmp(tileGuardName((TileGuard)99), "?") == 0);
}

// R2-C3: a receiver at sea (a ship, a platform, an atoll) sees nothing but
// open water across the whole 5x3 mosaic, and dark_nolabels water tiles are
// byte-identical -- so the identical-tile rule refused a real map and called
// it the provider's placeholder. Water is one flat colour; the placeholder
// carries text. Identical AND flat is a real, empty map.
TEST(mosaic_flat_identical_tiles_are_open_water) {
  MosaicGuard g;
  mosaicGuardInit(g);
  for (int i = 0; i < 15; i++) CHECK(mosaicGuardAdd(g, 0x0BADCAFEu, "\"abc\"", true));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
  // Not flat: still refused.
  MosaicGuard h;
  mosaicGuardInit(h);
  for (int i = 0; i < 15; i++) mosaicGuardAdd(h, 0x0BADCAFEu, nullptr, false);
  CHECK_EQ((int)mosaicGuardVerdict(h), (int)TILEG_IDENTICAL);
  // A flat tile does not excuse the provider's own mark.
  MosaicGuard k;
  mosaicGuardInit(k);
  CHECK(!mosaicGuardAdd(k, 0x0BADCAFEu, "\"wm-x\"", true));
  CHECK_EQ((int)mosaicGuardVerdict(k), (int)TILEG_PLACEHOLDER);
}

TEST(tile_pixels_flat) {
  uint16_t px[256 * 256];
  for (size_t i = 0; i < 256 * 256; i++) px[i] = 0x1082;
  CHECK(tilePixelsFlat(px, 256 * 256));
  px[256 * 256 - 1] = 0x1083;              // one pixel of coastline
  CHECK(!tilePixelsFlat(px, 256 * 256));
  px[256 * 256 - 1] = 0x1082;
  px[0] = 0;
  CHECK(!tilePixelsFlat(px, 256 * 256));
  CHECK(tilePixelsFlat(px, 1));
  CHECK(!tilePixelsFlat(px, 0));           // nothing decoded is not water
  CHECK(!tilePixelsFlat(nullptr, 5));
}
