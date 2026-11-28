// Host tests for logic/tile_provider: the tile URL template, the provider's
// tone remap and the luma both the resampler and tile_guard use. Every
// expected value below is worked out by hand in the comment beside it, not
// read back from the code (rule 27).
#include <string.h>
#include <string>
#include <vector>
#include "minitest.h"
#include "config.h"
#include "jpeg_builder.h"
#include "logic/crc32.h"
#include "logic/png_check.h"
#include "logic/tile_decode.h"
#include "logic/tile_provider.h"

namespace {
const char kEsriHost[] = "server.arcgisonline.com";
const char kEsriPath[] = "/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile/{z}/{y}/{x}";
const char kEsriZ7[] =
    "https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/"
    "MapServer/tile/7/42/63";
}  // namespace

// Esri's REST path is z/y/x: the template, not the code, carries the order.
TEST(tile_url_esri_is_z_y_x) {
  char url[192];
  CHECK(tileUrlFormat(url, sizeof(url), kEsriHost, kEsriPath, 7, 63, 42));
  CHECK_EQ((const char*)url, kEsriZ7);
  CHECK(tileUrlFormat(url, sizeof(url), "basemaps.cartocdn.com", "/dark_nolabels/{z}/{x}/{y}.png",
                      9, 300, 5));
  CHECK_EQ((const char*)url, "https://basemaps.cartocdn.com/dark_nolabels/9/300/5.png");
  // The grid's corners: 0 and 2^z - 1 are tiles, and z 0 has exactly one.
  CHECK(tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 0, 0, 0));
  CHECK_EQ((const char*)url, "https://h/0/0/0");
  CHECK(tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 30, 1073741823, 1073741823));
  CHECK_EQ((const char*)url, "https://h/30/1073741823/1073741823");
  // A template may repeat or omit a field.
  CHECK(tileUrlFormat(url, sizeof(url), "h", "/{z}{z}", 3, 1, 2));
  CHECK_EQ((const char*)url, "https://h/33");
}

// It fits exactly or it fails -- never a truncated URL that fetches some
// other tile.
TEST(tile_url_exact_fit_and_overflow) {
  const size_t n = strlen(kEsriZ7);
  char url[192];
  memset(url, 'x', sizeof(url));
  CHECK(tileUrlFormat(url, n + 1, kEsriHost, kEsriPath, 7, 63, 42));
  CHECK_EQ(strlen(url), n);
  for (size_t cap : {n, n - 1, (size_t)8, (size_t)1}) {
    memset(url, 'x', sizeof(url));
    CHECK(!tileUrlFormat(url, cap, kEsriHost, kEsriPath, 7, 63, 42));
    CHECK_EQ(url[0], '\0');
  }
  CHECK(!tileUrlFormat(url, 0, kEsriHost, kEsriPath, 7, 63, 42));
  CHECK_EQ(url[0], '\0');                          // cap 0: not even the NUL is written
}

TEST(tile_url_rejects_bad_templates_and_off_grid_tiles) {
  char url[192];
  const char* bad[] = {"/{q}", "/{z", "/{zz}", "/}", "/{}", "/{Z}", "/{x}{", "/{{z}}"};
  for (const char* t : bad) {
    CHECK(!tileUrlFormat(url, sizeof(url), "h", t, 1, 0, 0));
    CHECK_EQ(url[0], '\0');
  }
  CHECK(!tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 7, 128, 0));    // x = 2^7
  CHECK(!tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 7, 0, 128));
  CHECK(!tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 7, -1, 0));
  CHECK(!tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 7, 0, -1));
  CHECK(!tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", -1, 0, 0));
  CHECK(!tileUrlFormat(url, sizeof(url), "h", "/{z}/{x}/{y}", 31, 0, 0));
  CHECK(!tileUrlFormat(url, sizeof(url), nullptr, "/{z}", 1, 0, 0));
  CHECK(!tileUrlFormat(url, sizeof(url), "h", nullptr, 1, 0, 0));
  CHECK(!tileUrlFormat(nullptr, sizeof(url), "h", "/{z}", 1, 0, 0));
}

// Pinned to the provider (config.h's swap checklist names this test): the
// owner's remap for Esri World Dark Gray Base, as configured:
//   L' = clamp(12 + (68 - L) * 26 / 28)
TEST(tile_tone_configured_is_esris_remap) {
  const TileTone t = {AR_TILE_TONE_BASE, AR_TILE_TONE_PIVOT, AR_TILE_TONE_NUM, AR_TILE_TONE_DEN};
  CHECK_EQ(t.base, 12);
  CHECK_EQ(t.pivot, 68);
  CHECK_EQ(t.num, 26);
  CHECK_EQ(t.den, 28);
  CHECK_EQ((int)tileToneApply(t, 68), 12);         // the pivot lands on the base
  CHECK_EQ((int)tileToneApply(t, 34), 43);         // water: 12 + 884/28 = 12 + 31
  CHECK_EQ((int)tileToneApply(t, 0), 75);          // 12 + 1768/28 = 12 + 63
  CHECK_EQ((int)tileToneApply(t, 255), 0);         // 12 - 173 clamps to 0
  CHECK_EQ((int)tileToneApply(t, 81), 0);          // 12 + (-338/28 = -12)
  // C truncates toward zero; a floor would give 0 and 5. The preview tool
  // mirrors this, so these two are where a careless port would differ.
  CHECK_EQ((int)tileToneApply(t, 80), 1);          // 12 + (-312/28 = -11)
  CHECK_EQ((int)tileToneApply(t, 75), 6);          // 12 + (-182/28 = -6)
}

TEST(tile_tone_identity_clamps_and_degenerate) {
  const TileTone id = {0, 0, -1, 1};
  for (int l = 0; l < 256; l++) CHECK_EQ((int)tileToneApply(id, l), l);
  const TileTone zeroDen = {40, 3, 9, 0};          // a config typo, not a crash
  for (int l = 0; l < 256; l++) CHECK_EQ((int)tileToneApply(zeroDen, l), l);
  const TileTone hi = {300, 0, 0, 1};
  CHECK_EQ((int)tileToneApply(hi, 10), 255);
  const TileTone lo = {-300, 0, 0, 1};
  CHECK_EQ((int)tileToneApply(lo, 10), 0);
  // Out-of-range input is clamped to a luma first.
  CHECK_EQ((int)tileToneApply(id, -5), 0);
  CHECK_EQ((int)tileToneApply(id, 999), 255);
  // Extreme constants must not overflow: 2^31-ish products, done in 64 bits.
  const TileTone huge = {0, 2000000000, 2000000000, 1};
  CHECK_EQ((int)tileToneApply(huge, 0), 255);
  const TileTone negHuge = {0, -2000000000, 2000000000, 1};
  CHECK_EQ((int)tileToneApply(negHuge, 0), 0);
}

TEST(tile_tone_lut_matches_apply) {
  const TileTone t = {AR_TILE_TONE_BASE, AR_TILE_TONE_PIVOT, AR_TILE_TONE_NUM, AR_TILE_TONE_DEN};
  uint8_t lut[256];
  memset(lut, 0xEE, sizeof(lut));
  tileToneLut(t, lut);
  for (int l = 0; l < 256; l++) CHECK_EQ(lut[l], tileToneApply(t, l));
}

// swap565: the high byte of RGB565 first.
TEST(swap565_luma_values) {
  CHECK_EQ((int)swap565Luma(0x0000), 0);
  // White: 248, 252, 248 -> (19096 + 37800 + 7192) >> 8 = 64088 >> 8 = 250.
  CHECK_EQ((int)swap565Luma(0xFFFF), 250);
  // Esri open water (35,34,39) packs to RGB565 0x2104 = (4,8,4) -> 32,32,32,
  // swapped 0x0421 -> (32 * 256) >> 8 = 32.
  CHECK_EQ((int)swap565Luma(0x0421), 32);
  // Pure red RGB565 0xF800, swapped 0x00F8: 248 * 77 >> 8 = 74.
  CHECK_EQ((int)swap565Luma(0x00F8), 74);
  // Unswapped red read as swap565 is a blue-green: 0xF800 -> RGB565 0x00F8 =
  // (0, 7, 24) -> 0, 28, 192 -> (4200 + 5568) >> 8 = 38. Byte order matters.
  CHECK_EQ((int)swap565Luma(0xF800), 38);
}

// Whatever provider config.h names (provider-independent: reads config.h,
// pins nothing): at the deepest zoom maptiles' chooseZoom can pick (12) and
// the largest tile numbers there, its URL fits the device's buffer, is on
// its host, and carries the zoom and both tile numbers.
TEST(tile_url_configured_provider_fits_the_device_buffer) {
  char url[kTileUrlBytes];
  const int z = 12, last = (1 << z) - 1;
  CHECK(tileUrlFormat(url, sizeof(url), AR_TILE_HOST, AR_TILE_PATH, z, last, last));
  const std::string prefix = std::string("https://") + AR_TILE_HOST + "/";
  CHECK(strncmp(url, prefix.c_str(), prefix.size()) == 0);
  const char* p = strstr(url, "4095");
  CHECK(p != nullptr && strstr(p + 4, "4095") != nullptr);
  CHECK(strstr(url, "12") != nullptr);
  CHECK(AR_TILE_FORMAT == AR_TILE_FMT_JPEG || AR_TILE_FORMAT == AR_TILE_FMT_PNG);
  // The tone is one the LUT can use: den 0 would silently be the identity.
  CHECK(AR_TILE_TONE_DEN != 0);
  // The no-data threshold is a luma (or above 255, which turns it off).
  CHECK(AR_TILE_NODATA_LUMA > 0);
}

// Pinned to the provider (config.h's swap checklist names this test): Esri's
// tiles, on its host, as baseline JPEG, z/y/x.
TEST(tile_provider_is_esri_world_dark_gray_jpeg) {
  CHECK_EQ(std::string(AR_TILE_HOST), std::string(kEsriHost));
  CHECK_EQ(std::string(AR_TILE_PATH), std::string(kEsriPath));
  CHECK(AR_TILE_FORMAT == AR_TILE_FMT_JPEG);
  CHECK_EQ(AR_MAP_RECIPE, 5);
}

// The base-map credit has three forms (config.h), and each has its own
// invariant. Provider-independent: these read config.h and pin nothing.
//
// SHORT is the panel's, under the scope: ONE line of font_micro13 between the
// cards. Every codepoint must be in micro13's ranges (0x20-0x7E, 0xB0, 0xB7,
// 0x2039, 0x203A -- no copyright sign, so "(c)"), or it renders as a tofu box;
// 8 px a column, 20 px clear of either card. It must name Esri (Esri's
// minimum on a small map) and OpenStreetMap (OSMF's minimum form).
//
// FULL is the layer's whole copyrightText for the About card: 7-bit ASCII, no
// line breaks of its own (LVGL wraps it to the card), and the same words as
// the web's HTML: FULL with "(c)" as "&copy;" is HTML, so neither can be
// trimmed alone.
namespace {
// One UTF-8 codepoint from *p, advancing it; 0xFFFFFFFF if malformed.
uint32_t nextCp(const char*& p) {
  const uint8_t c = (uint8_t)*p++;
  if (c < 0x80) return c;
  int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
  if (more < 0) return 0xFFFFFFFFu;
  uint32_t cp = c & (0x3F >> more);
  for (; more > 0; more--) {
    const uint8_t k = (uint8_t)*p;
    if ((k & 0xC0) != 0x80) return 0xFFFFFFFFu;
    cp = (cp << 6) | (k & 0x3F);
    p++;
  }
  return cp;
}
bool inMicro13(uint32_t cp) {
  return (cp >= 0x20 && cp <= 0x7E) || cp == 0xB0 || cp == 0xB7 || cp == 0x2039 ||
         cp == 0x203A;
}
// Columns of a one-line micro13 text; -1 if any codepoint is not in the font.
int micro13Cols(const char* s) {
  int cols = 0;
  for (const char* p = s; *p;) {
    if (!inMicro13(nextCp(p))) return -1;
    cols++;
  }
  return cols;
}
std::string asHtml(const char* ascii) {
  std::string out;
  for (const char* p = ascii; *p; p++) {
    if (!strncmp(p, "(c)", 3)) { out += "&copy;"; p += 2; }
    else out += *p;
  }
  return out;
}
// Greedy word wrap at `cols` columns, LVGL's rule for a LONG_WRAP label in a
// monospaced face: lines it takes, or 0 if one word is wider than a line.
int wrapLines(const char* s, int cols) {
  int lines = 1, run = 0;
  for (const char* p = s; *p;) {
    while (*p == ' ') p++;
    const char* w = p;
    while (*p && *p != ' ') p++;
    const int len = (int)(p - w);
    if (len == 0) break;
    if (len > cols) return 0;
    if (run == 0) run = len;
    else if (run + 1 + len <= cols) run += 1 + len;
    else { lines++; run = len; }
  }
  return lines;
}
const int kAdvancePx = 8;     // JetBrains Mono Medium at 13 px, every glyph
}  // namespace

TEST(tile_attribution_short_is_one_panel_line) {
  const int kClearPx = 20;
  const int gutter = CARD_R_X - (CARD_L_X + CARD_W);            // 620 - 180 = 440
  const int maxCols = (gutter - 2 * kClearPx) / kAdvancePx;     // 50
  CHECK_EQ(maxCols, 50);
  CHECK(strchr(AR_TILE_ATTRIB_SHORT, '\n') == nullptr);
  const int cols = micro13Cols(AR_TILE_ATTRIB_SHORT);
  CHECK(cols > 0);
  CHECK(cols <= maxCols);
  CHECK(strstr(AR_TILE_ATTRIB_SHORT, "Esri") != nullptr);
  CHECK(strstr(AR_TILE_ATTRIB_SHORT, "OpenStreetMap") != nullptr);
  // The licence line under the full credit in the About card: one line too.
  CHECK(strchr(AR_TILE_DATA_LICENCE, '\n') == nullptr);
  CHECK(micro13Cols(AR_TILE_DATA_LICENCE) > 0);
  CHECK(strstr(AR_TILE_DATA_LICENCE, "ODbL") != nullptr);
}

TEST(tile_attribution_full_is_the_web_text_and_wraps_in_about) {
  for (const char* p = AR_TILE_ATTRIB_FULL; *p; p++) CHECK(*p >= 0x20 && *p <= 0x7E);
  CHECK_EQ(asHtml(AR_TILE_ATTRIB_FULL), std::string(AR_TILE_ATTRIB_HTML));
  CHECK(strstr(AR_TILE_ATTRIB_HTML, "\n") == nullptr);
  // The About card gives its children 364 - 2 x 14 pad - 2 x 1 border = 334
  // px (rule 26): 41 micro13 columns. 78 characters wrap at a word to
  // "Esri, HERE, Garmin, (c) OpenStreetMap" (37) and "contributors, and
  // the GIS user community" (40): two lines, 26 px.
  const int kAboutCols = 334 / kAdvancePx;
  CHECK_EQ(kAboutCols, 41);
  CHECK_EQ(wrapLines(AR_TILE_ATTRIB_FULL, kAboutCols), 2);
  CHECK_EQ(wrapLines("aaaa bbbb", 9), 1);       // the wrap rule itself
  CHECK_EQ(wrapLines("aaaa bbbb", 8), 2);
  CHECK_EQ(wrapLines("aaaaaaaaa", 8), 0);
}

// Pinned to the provider (the swap checklist in config.h names this test):
// Esri's own copyrightText for Canvas/World_Dark_Gray_Base, from the layer's
// ?f=json metadata, read 2026-11-07. The credit is that string, whole --
// "and the GIS user community" included -- not a shortening of it.
TEST(tile_attribution_is_esris_copyright_text) {
  // The panel's short form (Esri's and OSMF's minimums, owner's choice).
  CHECK_EQ(std::string(AR_TILE_ATTRIB_SHORT), std::string("Esri \xC2\xB7 (c) OpenStreetMap"));
  CHECK_EQ(std::string(AR_TILE_ATTRIB_HTML),
           std::string("Esri, HERE, Garmin, &copy; OpenStreetMap contributors, and the GIS "
                       "user community"));
}

// C-L7: Esri's layer metadata says its tile format is MIXED. Every tile seen
// so far was JPEG, but the body, not the configuration, says which decoder a
// tile needs: maptiles sniffs each one, and a PNG goes through png_check and
// the PNG decoder instead of failing jpeg_check and with it the whole mosaic.
namespace {
using Bytes = std::vector<uint8_t>;
void put32(Bytes& b, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(v >> s));
}
void pngChunk(Bytes& b, const char* type, const Bytes& data) {
  put32(b, (uint32_t)data.size());
  Bytes td(type, type + 4);
  td.insert(td.end(), data.begin(), data.end());
  b.insert(b.end(), td.begin(), td.end());
  put32(b, crc32Update(0, td.data(), td.size()));
}
// A 256x256 RGB8 PNG's structure (png_check never inflates the IDAT).
Bytes pngTile(uint32_t w = 256, uint32_t h = 256) {
  Bytes b = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}, hdr;
  put32(hdr, w);
  put32(hdr, h);
  hdr.insert(hdr.end(), {8, 2, 0, 0, 0});
  pngChunk(b, "IHDR", hdr);
  pngChunk(b, "IDAT", Bytes{0x78, 0x9c, 0x63, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01});
  pngChunk(b, "IEND", Bytes{});
  return b;
}
}  // namespace

TEST(tile_body_sniff_names_the_decoder) {
  const Bytes jpg = jpegb::jpegBuild(jpegb::JpegSpec());
  const Bytes png = pngTile();
  CHECK_EQ((int)tileBodySniff(jpg.data(), jpg.size()), (int)TILEB_JPEG);
  CHECK_EQ((int)tileBodySniff(png.data(), png.size()), (int)TILEB_PNG);
  // Each goes on to its own validator, which accepts it...
  CHECK_EQ((int)jpegCheck(jpg.data(), jpg.size(), 256, 256, 80 * 1024, nullptr), (int)JPG_OK);
  CHECK_EQ((int)pngCheck(png.data(), png.size(), 256, 256, nullptr), (int)PNG_OK);
  // ...and the other one would have refused it: a PNG through the JPEG path
  // is the bad-soi that used to fail the mosaic.
  CHECK_EQ((int)jpegCheck(png.data(), png.size(), 256, 256, 80 * 1024, nullptr), (int)JPG_BAD_SOI);
  CHECK(pngCheck(jpg.data(), jpg.size(), 256, 256, nullptr) != PNG_OK);
  // A PNG with the right magic is still png_check's to judge.
  const Bytes big = pngTile(257, 256);
  CHECK_EQ((int)tileBodySniff(big.data(), big.size()), (int)TILEB_PNG);
  CHECK(pngCheck(big.data(), big.size(), 256, 256, nullptr) != PNG_OK);
}

TEST(tile_body_sniff_wants_the_whole_signature) {
  const uint8_t png[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  const uint8_t jpg[3] = {0xFF, 0xD8, 0xFF};
  CHECK_EQ((int)tileBodySniff(png, 8), (int)TILEB_PNG);
  CHECK_EQ((int)tileBodySniff(png, 7), (int)TILEB_OTHER);
  CHECK_EQ((int)tileBodySniff(jpg, 3), (int)TILEB_JPEG);
  CHECK_EQ((int)tileBodySniff(jpg, 2), (int)TILEB_OTHER);
  CHECK_EQ((int)tileBodySniff(nullptr, 8), (int)TILEB_OTHER);
  CHECK_EQ((int)tileBodySniff(png, 0), (int)TILEB_OTHER);
  // Every byte of the PNG signature counts (it exists to catch mangling).
  for (int i = 0; i < 8; i++) {
    uint8_t m[8];
    memcpy(m, png, 8);
    m[i] ^= 0x20;
    CHECK_EQ((int)tileBodySniff(m, 8), (int)TILEB_OTHER);
  }
  const uint8_t html[] = "<html><body>Service unavailable</body></html>";
  const uint8_t gif[] = "GIF89a";
  CHECK_EQ((int)tileBodySniff(html, sizeof(html) - 1), (int)TILEB_OTHER);
  CHECK_EQ((int)tileBodySniff(gif, sizeof(gif) - 1), (int)TILEB_OTHER);
  CHECK(strcmp(tileBodyName(TILEB_JPEG), "jpeg") == 0);
  CHECK(strcmp(tileBodyName(TILEB_PNG), "png") == 0);
  CHECK(strcmp(tileBodyName(TILEB_OTHER), "other") == 0);
  CHECK(strcmp(tileBodyName((TileBody)9), "?") == 0);
}

