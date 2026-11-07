// Host tests for logic/cache_rec: the self-describing on-flash cache records.
#include "minitest.h"
#include "config.h"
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

// ---- R2-C1: an upgrade keeps the maps a v7.2.x device already has ----
namespace {
const size_t kPx = 800u * 480u * 2u;     // MAP_BUF_BYTES
const double kLat = 12.0, kLon = 34.0;   // synthetic, nowhere in particular
}  // namespace

// The v7.2.6 key for this home. Before R2-C1 its "r3" suffix differed from
// the code's "r4", so the boot path wiped all four ranges (four FAT updates)
// and rewrote the key: five flash operations, and no map.
TEST(map_key_upgrade_from_v726_writes_nothing) {
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3", kLat, kLon), MAPKEY_KEEP);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r2", kLat, kLon), MAPKEY_KEEP);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000", kLat, kLon), MAPKEY_KEEP);   // pre-7.2.4
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r4", kLat, kLon), MAPKEY_KEEP);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r9", kLat, kLon), MAPKEY_KEEP); // a later recipe
}

// Only the place moves a key; a garbled or absent key is "unknown place".
TEST(map_key_rekeys_on_another_place_or_garbage) {
  CHECK_EQ(mapKeyBootPlan("12.000001,34.000000,r3", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000,-34.000000,r3", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan(nullptr, kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,rX", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3junk", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("nan,34.000000,r3", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.0x,34.000000,r3", kLat, kLon), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("95.000000,34.000000,r3", 95.0, kLon), MAPKEY_REKEY);  // off the globe
}

TEST(map_key_format_parse_roundtrip) {
  char buf[48];
  mapKeyFormat(buf, sizeof(buf), -33.123456, 151.5, 4);
  CHECK_EQ((const char*)buf, "-33.123456,151.500000,r4");
  MapKey k;
  CHECK(mapKeyParse(buf, &k));
  CHECK_EQ(k.recipe, 4u);
  CHECK(k.lat == -33.123456 && k.lon == 151.5);
  CHECK(mapKeyParse("1.5,-2.25", &k));
  CHECK_EQ(k.recipe, 0u);
  CHECK(!mapKeyParse("1.5,-2.25,r", &k));
  CHECK(!mapKeyParse("1.5,,r3", &k));
  CHECK(!mapKeyParse(" 1.5,2,r3", &k));
}

TEST(map_key_legacy_only_from_trailerless_firmware_at_this_home) {
  CHECK(mapKeyAllowsLegacy("12.000000,34.000000,r3", kLat, kLon));
  CHECK(mapKeyAllowsLegacy("12.000000,34.000000", kLat, kLon));
  // Written by v7.3+: every file it wrote has a trailer, so a bare one is junk.
  CHECK(!mapKeyAllowsLegacy("12.000000,34.000000,r4", kLat, kLon));
  CHECK(!mapKeyAllowsLegacy("12.100000,34.000000,r3", kLat, kLon));
  CHECK(!mapKeyAllowsLegacy("garbage", kLat, kLon));
  CHECK(!mapKeyAllowsLegacy(nullptr, kLat, kLon));
}

// The reviewer's cheapest failing test: a v7.2.6-shaped file with a matching
// key is USE_LEGACY. Before R2-C1 the size test rejected it outright.
TEST(map_cache_classify_keeps_v726_file) {
  CHECK_EQ(mapCacheClassify(kPx, kPx, nullptr, 4, 100, kLat, kLon, true), MAPC_USE_LEGACY);
  CHECK_EQ(mapCacheClassify(kPx, kPx, nullptr, 4, 100, kLat, kLon, false), MAPC_REJECT);
}

TEST(map_cache_classify_trailer_rules) {
  uint8_t t[kMapTrailerBytes];
  mapTrailerEncode(t, 4, 100, kLat, kLon);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, 4, 100, kLat, kLon, false), MAPC_USE);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, 4, 100, kLat, kLon, true), MAPC_USE);
  // A trailer for another range or place is never "legacy": it proves the
  // file is something else. (An OLDER recipe with this range and place is
  // legacy since recipe 5: map_older_recipe_file_is_kept_until_replaced.)
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, 4, 50, kLat, kLon, true), MAPC_REJECT);
  // A trailer from a LATER recipe than the code (a downgrade) proves nothing
  // this firmware can vouch for.
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, 3, 100, kLat, kLon, true), MAPC_REJECT);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, nullptr, 4, 100, kLat, kLon, true),
           MAPC_REJECT);
  // Truncated (a crash mid-write) or oversized: neither shape.
  CHECK_EQ(mapCacheClassify(kPx - 1, kPx, nullptr, 4, 100, kLat, kLon, true), MAPC_REJECT);
  CHECK_EQ(mapCacheClassify(kPx + 1, kPx, nullptr, 4, 100, kLat, kLon, true), MAPC_REJECT);
  CHECK_EQ(mapCacheClassify(0, kPx, nullptr, 4, 100, kLat, kLon, true), MAPC_REJECT);
}

// R3-C1: a home pasted with a seventh decimal must match the key mapKeyFormat
// wrote for it. %.6f rounds the exact binary value while micro() rounded the
// product half away from zero, so ~9.6% of such homes "moved" at every boot
// and wiped the cache. Synthetic coordinates (a fixed LCG, not a real place).
TEST(map_key_seven_decimal_home_matches_its_own_key) {
  char key[48];
  mapKeyFormat(key, sizeof key, 5.9125485, -7.0091745, 3);   // the reviewer's case
  CHECK_EQ(mapKeyBootPlan(key, 5.9125485, -7.0091745), MAPKEY_KEEP);
  CHECK(mapKeyAllowsLegacy(key, 5.9125485, -7.0091745));
  uint32_t s = 12345u;
  int rekey = 0, noLegacy = 0;
  for (int i = 0; i < 100000; i++) {
    s = s * 1664525u + 1013904223u;
    const double lat = ((int32_t)(s % 1700000000u) - 850000000) / 1e7;   // +-85
    s = s * 1664525u + 1013904223u;
    const double lon = ((int64_t)(s % 3600000000u) - 1800000000) / 1e7;  // +-180
    mapKeyFormat(key, sizeof key, lat, lon, 3);
    if (mapKeyBootPlan(key, lat, lon) != MAPKEY_KEEP) rekey++;
    if (!mapKeyAllowsLegacy(key, lat, lon)) noLegacy++;
  }
  CHECK_EQ(rekey, 0);
  CHECK_EQ(noLegacy, 0);
}

// ...but the tolerance is the printing's half microdegree and no more: a home
// one whole microdegree from the key is another home.
TEST(map_key_tolerance_is_half_a_microdegree) {
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3", 12.0000005, 34.0), MAPKEY_KEEP);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3", 11.9999995, 34.0), MAPKEY_KEEP);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3", 12.0000006, 34.0), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3", 12.0, 34.0000010), MAPKEY_REKEY);
  CHECK_EQ(mapKeyBootPlan("12.000000,34.000000,r3", 12.0, 33.9999994), MAPKEY_REKEY);
  CHECK(!mapKeyAllowsLegacy("12.000000,34.000000,r3", 12.0000006, 34.0));
}

// ---- v7.3.0: the provider moved (CARTO -> Esri), so the recipe moved ----

// Rule 24: the recipe must change with the pixels. A file written under the
// CARTO recipe (4) must no longer pass as verified, or a device that cached
// CARTO -- including CARTO's placeholder -- would never fetch the Esri map.
TEST(map_recipe_bumped_for_the_provider_switch) {
  CHECK(AR_MAP_RECIPE > 4);
  uint8_t t[kMapTrailerBytes];
  mapTrailerEncode(t, 4, 100, kLat, kLon);
  CHECK(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat, kLon,
                         false) != MAPC_USE);
  mapTrailerEncode(t, AR_MAP_RECIPE, 100, kLat, kLon);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat, kLon,
                            false),
           MAPC_USE);
}

// ... but the old file is not junk: its trailer proves the range and the
// place, only the style is out of date. It is kept on screen exactly like a
// v7.2.x file (R2-C1) -- shown, never counted as cached, and replaced in
// place by the first verified fetch -- so an upgrade during a provider
// outage still shows a map. Only the range and place it proves are honoured.
TEST(map_older_recipe_file_is_kept_until_replaced) {
  uint8_t t[kMapTrailerBytes];
  mapTrailerEncode(t, 4, 100, kLat, kLon);
  for (bool legacyKey : {false, true})
    CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat, kLon,
                              legacyKey),
             MAPC_USE_LEGACY);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 50, kLat, kLon, true),
           MAPC_REJECT);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat + 0.1, kLon,
                            true),
           MAPC_REJECT);
  // A damaged old trailer is not "old", it is damaged.
  t[9] ^= 1;
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat, kLon, true),
           MAPC_REJECT);
  // No recipe below the first trailer recipe ever wrote a trailer: a trailer
  // claiming one is forged or corrupt.
  mapTrailerEncode(t, kMapFirstTrailerRecipe - 1, 100, kLat, kLon);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat, kLon, true),
           MAPC_REJECT);
  mapTrailerEncode(t, AR_MAP_RECIPE + 1, 100, kLat, kLon);
  CHECK_EQ(mapCacheClassify(kPx + kMapTrailerBytes, kPx, t, AR_MAP_RECIPE, 100, kLat, kLon, true),
           MAPC_REJECT);
}

// Boot writes stay at zero across the bump: every key a released or RC
// firmware wrote for this home is KEEP, and only the r3-and-older keys
// license trailer-less files.
TEST(map_recipe_bump_writes_nothing_at_boot) {
  char key[48];
  for (uint32_t r : {0u, 3u, 4u, (uint32_t)AR_MAP_RECIPE}) {
    mapKeyFormat(key, sizeof(key), kLat, kLon, r);
    CHECK_EQ(mapKeyBootPlan(key, kLat, kLon), MAPKEY_KEEP);
  }
  mapKeyFormat(key, sizeof(key), kLat, kLon, AR_MAP_RECIPE);
  CHECK(!mapKeyAllowsLegacy(key, kLat, kLon));
}
