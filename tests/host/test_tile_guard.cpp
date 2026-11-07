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
  for (const char* t : tiles) CHECK(mosaicGuardAdd(g, hashOf(t), "\"abc-123\""));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
}

TEST(mosaic_placeholder_etag_rejected_at_first_tile) {
  MosaicGuard g;
  mosaicGuardInit(g);
  CHECK(mosaicGuardAdd(g, hashOf("a"), "\"abc\""));
  // false = stop fetching now: 14 more TLS fetches would only fetch the same.
  CHECK(!mosaicGuardAdd(g, hashOf("b"), "\"wm-da89c20e77c1-dark\""));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_PLACEHOLDER);
  CHECK(!mosaicGuardAdd(g, hashOf("c"), "\"abc\""));   // stays rejected
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_PLACEHOLDER);
}

TEST(mosaic_identical_tiles_rejected) {
  // The same placeholder without the tell-tale ETag (a proxy may strip it).
  MosaicGuard g;
  mosaicGuardInit(g);
  for (int i = 0; i < 15; i++) CHECK(mosaicGuardAdd(g, 0xCC3F3136u, nullptr));
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_IDENTICAL);
  // One differing tile anywhere makes it a real mosaic.
  MosaicGuard h;
  mosaicGuardInit(h);
  for (int i = 0; i < 14; i++) mosaicGuardAdd(h, 0xCC3F3136u, nullptr);
  mosaicGuardAdd(h, 0x12345678u, nullptr);
  CHECK_EQ((int)mosaicGuardVerdict(h), (int)TILEG_OK);
}

TEST(mosaic_degenerate_counts) {
  MosaicGuard g;
  mosaicGuardInit(g);
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_EMPTY);      // nothing fetched
  mosaicGuardAdd(g, 7u, "");
  // A single tile cannot be compared with anything (the polar rows can leave
  // just one row); it is not evidence either way.
  CHECK_EQ((int)mosaicGuardVerdict(g), (int)TILEG_OK);
  CHECK(strcmp(tileGuardName(TILEG_PLACEHOLDER), "provider_placeholder") == 0);
  CHECK(strcmp(tileGuardName(TILEG_IDENTICAL), "provider_placeholder") == 0);
  CHECK(strcmp(tileGuardName(TILEG_OK), "ok") == 0);
  CHECK(strcmp(tileGuardName(TILEG_EMPTY), "no_tiles") == 0);
  CHECK(strcmp(tileGuardName((TileGuard)99), "?") == 0);
}
