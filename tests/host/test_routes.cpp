// Host tests for logic/route_table (B7: security review C6).
//
// v7.3.0 option B: the table is RAM only. The /rt/tbl mirror, its flush
// schedule, the flush before a reboot and the boot load are gone, because
// every FATFS write is a whole-screen shake (rule 22). What is left is the
// key, the lookup, the store and its validation (test_text.cpp).
#include <string.h>
#include "minitest.h"
#include "logic/route_table.h"

TEST(route_key_is_shared_by_lookup_and_store) {
  char a[10], b[10], c[10];
  routeKeyFromCallsign("UAL123  ", a);
  routeKeyFromCallsign("  ual123", b);
  routeKeyFromCallsign("UAL-123", c);
  CHECK_EQ((const char*)a, "UAL123");
  CHECK_EQ((const char*)b, "UAL123");
  CHECK_EQ((const char*)c, "UAL123");                 // v7.2.6: lookup "UAL-123", store "UAL123"
  char d[10];
  routeKeyFromCallsign("ABCDEFGHIJKL", d);
  CHECK_EQ((const char*)d, "ABCDEFGHI");              // 9 + NUL
  char e[10];
  routeKeyFromCallsign("<>\"'& ", e);
  CHECK_EQ((const char*)e, "");
  char f[10];
  routeKeyFromCallsign("", f);
  CHECK_EQ((const char*)f, "");
}

// A cache hit re-posting the same route must report "no change": the caller
// stores only network answers, and an identical one must not move a record.
TEST(route_store_reports_only_a_real_change) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(routeStore(t, "UAL1", "ORD", "SFO", "United"));
  CHECK(!routeStore(t, "UAL1", "ORD", "SFO", "United"));
  CHECK_EQ(t.n, 1);
  CHECK(routeStore(t, "UAL1", "ORD", "DEN", "United"));      // updated in place
  CHECK_EQ(t.n, 1);
  CHECK_EQ((const char*)t.recs[routeFind(t, "UAL1")].dst, "DEN");
  CHECK(!routeStore(t, "", "ORD", "DEN", "x"));
  CHECK(!routeStore(t, nullptr, "ORD", "DEN", "x"));
}

TEST(route_store_evicts_oldest_when_full) {
  RouteRec recs[3];
  RouteTable t;
  routeTableInit(t, recs, 3);
  routeStore(t, "A", "AAA", "BBB", "");
  routeStore(t, "B", "AAA", "BBB", "");
  routeStore(t, "C", "AAA", "BBB", "");
  routeStore(t, "D", "AAA", "BBB", "");
  CHECK_EQ(t.n, 3);
  CHECK_EQ(routeFind(t, "A"), -1);
  CHECK(routeFind(t, "D") >= 0);
  CHECK(routeFind(t, "B") >= 0);
  CHECK(routeFind(t, "C") >= 0);
}

// A record filled to every width stays NUL-terminated inside each field, so
// strcmp and strlcpy on one never read into the next; an airline one byte too
// long for its field is refused, not cut (textIsFree).
TEST(route_store_fills_every_field_and_keeps_it_terminated) {
  RouteRec* one = new RouteRec[1];         // heap-exact: an overread is an ASan report
  memset(one, 'X', sizeof(RouteRec));
  RouteTable t;
  routeTableInit(t, one, 1);
  const char air27[] = "An airline of 27 characters";
  CHECK_EQ(strlen(air27), sizeof(one->air) - 1);
  CHECK(!routeStore(t, "ABCDEFGHI", "KSFO", "EGLL", "An airline of 28 characters!"));
  CHECK_EQ(t.n, 0);
  CHECK(routeStore(t, "ABCDEFGHI", "KSFO", "EGLL", air27));
  CHECK(memchr(one->cs, 0, sizeof(one->cs)) != nullptr);
  CHECK(memchr(one->org, 0, sizeof(one->org)) != nullptr);
  CHECK(memchr(one->dst, 0, sizeof(one->dst)) != nullptr);
  CHECK(memchr(one->air, 0, sizeof(one->air)) != nullptr);
  CHECK_EQ((const char*)one->air, air27);
  CHECK_EQ(routeFind(t, "ABCDEFGHI"), 0);
  delete[] one;
}

TEST(route_table_without_storage_is_inert) {
  RouteTable t;
  routeTableInit(t, nullptr, 192);
  CHECK_EQ(t.cap, 0);
  CHECK(!routeStore(t, "UAL1", "ORD", "SFO", ""));
  CHECK_EQ(routeFind(t, "UAL1"), -1);
  CHECK_EQ(routeFind(t, ""), -1);
  CHECK_EQ(routeFind(t, nullptr), -1);
  RouteRec recs[1];
  routeTableInit(t, recs, 0);              // storage but no room
  CHECK(!routeStore(t, "UAL1", "ORD", "SFO", ""));
}
