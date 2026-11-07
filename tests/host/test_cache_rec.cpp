// Host tests for logic/cache_rec: the self-describing on-flash cache records.
#include "minitest.h"
#include "logic/cache_rec.h"

TEST(map_trailer_roundtrip) {
  uint8_t t[kMapTrailerBytes];
  mapTrailerEncode(t, 4, 100, 12.345678, -34.5);
  CHECK(mapTrailerMatches(t, 4, 100, 12.345678, -34.5));
  // Sub-microdegree noise is the same place (the key file uses %.6f).
  CHECK(mapTrailerMatches(t, 4, 100, 12.3456781, -34.4999999));
}

// C2: a blob written for one range must never load as another.
TEST(map_trailer_rejects_other_range_recipe_or_place) {
  uint8_t t[kMapTrailerBytes];
  mapTrailerEncode(t, 4, 150, 12.0, 34.0);
  CHECK(!mapTrailerMatches(t, 4, 50, 12.0, 34.0));
  CHECK(!mapTrailerMatches(t, 3, 150, 12.0, 34.0));
  CHECK(!mapTrailerMatches(t, 4, 150, 12.000002, 34.0));
  CHECK(!mapTrailerMatches(t, 4, 150, 12.0, -34.0));
}

TEST(map_trailer_rejects_damage) {
  uint8_t t[kMapTrailerBytes];
  mapTrailerEncode(t, 4, 100, 1.0, 2.0);
  for (size_t i = 0; i < kMapTrailerBytes; i++) {
    uint8_t d[kMapTrailerBytes];
    for (size_t k = 0; k < kMapTrailerBytes; k++) d[k] = t[k];
    d[i] ^= 0x10;
    CHECK(!mapTrailerMatches(d, 4, 100, 1.0, 2.0));
  }
  // A v7.2.6 file carries no trailer: its last 24 bytes are pixels.
  uint8_t pixels[kMapTrailerBytes] = {0};
  CHECK(!mapTrailerMatches(pixels, 4, 100, 1.0, 2.0));
  uint8_t ff[kMapTrailerBytes];
  for (size_t k = 0; k < kMapTrailerBytes; k++) ff[k] = 0xFF;
  CHECK(!mapTrailerMatches(ff, 4, 100, 1.0, 2.0));
}
