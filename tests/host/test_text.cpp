// Host tests for logic/text_valid and the B6 (security review S9) uses of it:
// feeder strings, route strings, and refusing to replay a bad cached route.
#include <string.h>
#include "minitest.h"
#include "logic/text_valid.h"
#include "logic/feed_sanitize.h"
#include "logic/route_table.h"

TEST(text_hex_accepts_only_icao_form) {
  char h[8];
  CHECK(textHexClean("a1b2c3", h));   CHECK_EQ((const char*)h, "a1b2c3");
  CHECK(textHexClean("A1B2C3", h));   CHECK_EQ((const char*)h, "a1b2c3");
  CHECK(textHexClean("~0f12ab", h));  CHECK_EQ((const char*)h, "~0f12ab");
  CHECK(!textHexClean("a1b2c", h));   CHECK_EQ((const char*)h, "");
  CHECK(!textHexClean("a1b2c3d", h));
  CHECK(!textHexClean("a1b2g3", h));
  CHECK(!textHexClean("<img>", h));
  CHECK(!textHexClean("~~a1b2c", h));
  CHECK(!textHexClean("", h));
  CHECK(!textHexClean(nullptr, h));
}

TEST(text_squawk_is_four_octal_digits) {
  char s[6];
  textSquawkClean("7700", s, sizeof(s)); CHECK_EQ((const char*)s, "7700");
  textSquawkClean("1200", s, sizeof(s)); CHECK_EQ((const char*)s, "1200");
  textSquawkClean("7800", s, sizeof(s)); CHECK_EQ((const char*)s, "");   // 8 is not octal
  textSquawkClean("770", s, sizeof(s));  CHECK_EQ((const char*)s, "");
  textSquawkClean("77000", s, sizeof(s)); CHECK_EQ((const char*)s, "");
  textSquawkClean("<b>", s, sizeof(s));  CHECK_EQ((const char*)s, "");
  textSquawkClean(nullptr, s, sizeof(s)); CHECK_EQ((const char*)s, "");
  char tiny[3];
  textSquawkClean("7700", tiny, sizeof(tiny)); CHECK_EQ((const char*)tiny, "");
}

// readsb pads `flight` to eight characters ("AMX004  "). Kept, the padding
// was invisible on a label hung RIGHT of its blip and a 16 px gap on one hung
// LEFT, where the text is right-aligned so it ends at the glyph -- the spaces
// ended there instead. A watchlist hit would have read "[AMX004  ]".
TEST(text_ident_trims_feeder_padding) {
  char b[32];
  textIdentClean("AMX004  ", b, sizeof(b));       CHECK_EQ((const char*)b, "AMX004");
  textIdentClean("  AMX004", b, sizeof(b));       CHECK_EQ((const char*)b, "AMX004");
  textIdentClean(" G-ABCD ", b, sizeof(b));       CHECK_EQ((const char*)b, "G-ABCD");
  textIdentClean("        ", b, sizeof(b));       CHECK_EQ((const char*)b, "");
  textIdentClean("", b, sizeof(b));               CHECK_EQ((const char*)b, "");
  textIdentClean(nullptr, b, sizeof(b));          CHECK_EQ((const char*)b, "");
  // Trim AFTER filtering: a dropped character must not shield a space.
  textIdentClean(" <AB> ", b, sizeof(b));         CHECK_EQ((const char*)b, "AB");
  textIdentClean("AB ", b, sizeof(b));        CHECK_EQ((const char*)b, "AB");
  // Inner spaces are content, not padding.
  textIdentClean("A B", b, sizeof(b));            CHECK_EQ((const char*)b, "A B");
  // Leading padding must not spend the output's capacity: twelve bytes hold
  // eleven characters of callsign, however many spaces precede it.
  char c[12];
  textIdentClean("    ABCDEFGHIJK", c, sizeof(c)); CHECK_EQ((const char*)c, "ABCDEFGHIJK");
  // Truncation that lands on a space leaves no trailing space either.
  char d[5];
  textIdentClean("ABC DEF", d, sizeof(d));        CHECK_EQ((const char*)d, "ABC");
}

TEST(text_ident_and_free_alphabets) {
  char b[32];
  textIdentClean("UAL123", b, sizeof(b));         CHECK_EQ((const char*)b, "UAL123");
  textIdentClean("G-ABCD", b, sizeof(b));         CHECK_EQ((const char*)b, "G-ABCD");
  textIdentClean("<script>x", b, sizeof(b));      CHECK_EQ((const char*)b, "scriptx");
  textIdentClean("A\"B'C&D/E", b, sizeof(b));     CHECK_EQ((const char*)b, "ABCDE");
  textFreeClean("Boeing 737-800 (BBJ2)", b, sizeof(b));
  CHECK_EQ((const char*)b, "Boeing 737-800 (BBJ2)");
  textFreeClean("<img src=x onerror=1>", b, sizeof(b));
  CHECK_EQ((const char*)b, "img src=x onerror=1");
  textFreeClean("Aerom\xc3\xa9xico", b, sizeof(b)); CHECK_EQ((const char*)b, "Aeromxico");
  textFreeClean("a\nb\tc\x7f", b, sizeof(b));     CHECK_EQ((const char*)b, "abc");
  char small[4];
  textFreeClean("abcdef", small, sizeof(small));  CHECK_EQ((const char*)small, "abc");
  textDigitsClean("19x98", b, sizeof(b));         CHECK_EQ((const char*)b, "1998");
  textFreeClean(nullptr, b, sizeof(b));           CHECK_EQ((const char*)b, "");
  CHECK(textIsFree("Delta Air Lines", 28));
  CHECK(!textIsFree("Bad <b>", 28));
  CHECK(!textIsFree("abc", 3));                    // no terminator in the field
  CHECK(!textIsFree(nullptr, 3));
}

TEST(text_airport_codes) {
  CHECK(textAirportValid(""));
  CHECK(textAirportValid("ORD"));
  CHECK(textAirportValid("KORD"));
  CHECK(textAirportValid("A1B"));
  CHECK(!textAirportValid("or"));
  CHECK(!textAirportValid("ord"));
  CHECK(!textAirportValid("ABCDE"));
  CHECK(!textAirportValid("<b>"));
  CHECK(!textAirportValid(nullptr));
}

TEST(feed_strings_cleaned_at_ingress) {
  ApiPlane p;
  memset(&p, 0, sizeof(p));
  strcpy(p.hex, "ABCDEF");
  strcpy(p.flight, "UAL1<b>");
  strcpy(p.reg, "N1'2");
  strcpy(p.typeCode, "B7\"38");
  strcpy(p.category, "A3");
  strcpy(p.squawk, "7900");
  strcpy(p.desc, "<svg onload=1>");
  strcpy(p.ownOp, "Air & Co");
  strcpy(p.year, "2O19");
  const ApiPlane c = feedCleanStrings(p);
  CHECK_EQ((const char*)c.hex, "abcdef");
  CHECK_EQ((const char*)c.flight, "UAL1b");
  CHECK_EQ((const char*)c.reg, "N12");
  CHECK_EQ((const char*)c.typeCode, "B738");
  CHECK_EQ((const char*)c.category, "A3");
  CHECK_EQ((const char*)c.squawk, "");
  CHECK_EQ((const char*)c.desc, "svg onload=1");
  CHECK_EQ((const char*)c.ownOp, "Air  Co");
  CHECK_EQ((const char*)c.year, "219");
  CHECK_EQ((const char*)p.flight, "UAL1<b>");   // input untouched
}

// The wire-to-Track path, not just the helper: readsb's padding is gone by the
// time a plane reaches the track table.
TEST(feed_strings_lose_feeder_padding_at_ingress) {
  ApiPlane p;
  memset(&p, 0, sizeof(p));
  strcpy(p.hex, "abcdef");
  strcpy(p.flight, "AMX004  ");
  strcpy(p.reg, " XA-ABC");
  strcpy(p.typeCode, "B788 ");
  strcpy(p.category, "A5 ");
  const ApiPlane c = feedCleanStrings(p);
  CHECK_EQ((const char*)c.flight, "AMX004");
  CHECK_EQ((const char*)c.reg, "XA-ABC");
  CHECK_EQ((const char*)c.typeCode, "B788");
  CHECK_EQ((const char*)c.category, "A5");
}

// The smallest capacities, against a sentinel: nothing written past cap.
TEST(text_ident_small_caps_stay_in_bounds) {
  char b[4];
  memset(b, '#', sizeof(b));
  textIdentClean("AB", b, 0);            CHECK(b[0] == '#');
  textIdentClean("AB", b, 1);            CHECK(b[0] == '\0'); CHECK(b[1] == '#');
  memset(b, '#', sizeof(b));
  textIdentClean("  A", b, 2);           CHECK_EQ((const char*)b, "A"); CHECK(b[2] == '#');
  memset(b, '#', sizeof(b));
  textIdentClean(" ", b, 2);             CHECK_EQ((const char*)b, "");  CHECK(b[2] == '#');
  textIdentClean("AB", nullptr, 4);      // must not crash
}

TEST(route_store_refuses_invalid_fields) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(!routeStore(t, "UAL1", "<b>", "SFO", "United", 0));
  CHECK(!routeStore(t, "UAL1", "ORD", "sfo", "United", 0));
  CHECK(!routeStore(t, "UAL1", "ORD", "SFO", "Un<i>ted", 0));
  CHECK_EQ(t.n, 0);
  CHECK(routeStore(t, "UAL1", "ORD", "SFO", "United", 0));
  CHECK(routeStore(t, "DAL2", "", "", "", 0));      // a cached 404 is valid
}

TEST(route_clean_result_from_adsbdb) {
  char org[5], dst[5], air[28];
  routeCleanResult("ORD", "sfo", "United <script>", org, dst, air);
  CHECK_EQ((const char*)org, "ORD");
  CHECK_EQ((const char*)dst, "");               // not an airport code: unknown
  CHECK_EQ((const char*)air, "United script");
  routeCleanResult(nullptr, "KSFO", "Aerom\xc3\xa9xico", org, dst, air);
  CHECK_EQ((const char*)org, "");
  CHECK_EQ((const char*)dst, "KSFO");
  CHECK_EQ((const char*)air, "Aeromxico");
}

// A v7.2.6 /rt/tbl holds whatever adsbdb said, unvalidated. A record today's
// rules would not write must not be replayed into the UI, MQTT or the API.
TEST(route_load_drops_records_failing_validation) {
  RouteRec recs[4];
  memset(recs, 0, sizeof(recs));
  strcpy(recs[0].cs, "UAL1"); strcpy(recs[0].org, "ORD"); strcpy(recs[0].air, "United");
  strcpy(recs[1].cs, "BAD1"); strcpy(recs[1].org, "<b>");
  strcpy(recs[2].cs, "BAD2"); strcpy(recs[2].air, "<img src=x>");
  strcpy(recs[3].cs, "BAD3"); strcpy(recs[3].air, "Aerom\xc3\xa9xico");
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK_EQ(routeLoadSanitize(t, 4), 1);
  CHECK_EQ((const char*)t.recs[0].cs, "UAL1");
}
