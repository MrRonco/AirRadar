// Host tests for logic/route_table (B7: security review C6).
#include <stdio.h>
#include <string.h>
#include "minitest.h"
#include "logic/route_table.h"

static const uint32_t kFlush = 900000;   // the firmware's 15 min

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

TEST(route_store_identical_does_not_dirty) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(routeStore(t, "UAL1", "ORD", "SFO", "United", 1000));
  routeMarkFlushed(t);
  // A cache hit re-posting the same route must not cost a flash write.
  CHECK(!routeStore(t, "UAL1", "ORD", "SFO", "United", 2000));
  CHECK(!t.dirty);
  CHECK(routeStore(t, "UAL1", "ORD", "DEN", "United", 3000));
  CHECK(t.dirty);
  CHECK(!routeStore(t, "", "ORD", "DEN", "x", 3000));
}

TEST(route_flush_deadline_from_first_change) {
  RouteRec recs[8];
  RouteTable t;
  routeTableInit(t, recs, 8);
  routeStore(t, "A1", "AAA", "BBB", "", 0);
  // A new callsign every 9 s (the route walk's cadence) must not keep
  // pushing the flush out: v7.2.6 re-armed it on every store.
  char key[10];
  for (uint32_t ms = 9000; ms < kFlush; ms += 9000) {
    snprintf(key, sizeof(key), "B%u", (unsigned)(ms / 9000));
    routeStore(t, key, "AAA", "BBB", "", ms);
  }
  CHECK(routeFlushDue(t, kFlush, kFlush));
  routeMarkFlushed(t);
  CHECK(!routeFlushDue(t, kFlush + 1, kFlush));
  routeStore(t, "C1", "AAA", "BBB", "", kFlush + 5);
  CHECK(!routeFlushDue(t, kFlush + 6, kFlush));
  CHECK(routeFlushDue(t, 2 * kFlush + 5, kFlush));
}

TEST(route_store_evicts_oldest_when_full) {
  RouteRec recs[3];
  RouteTable t;
  routeTableInit(t, recs, 3);
  routeStore(t, "A", "AAA", "BBB", "", 0);
  routeStore(t, "B", "AAA", "BBB", "", 0);
  routeStore(t, "C", "AAA", "BBB", "", 0);
  routeStore(t, "D", "AAA", "BBB", "", 0);
  CHECK_EQ(t.n, 3);
  CHECK_EQ(routeFind(t, "A"), -1);
  CHECK(routeFind(t, "D") >= 0);
  CHECK(routeFind(t, "B") >= 0);
}

// A torn or hand-made /rt/tbl record with no terminator used to make strcmp
// and strlcpy read into the next record (and past the end for the last one).
TEST(route_load_leaves_every_kept_field_terminated) {
  RouteRec recs[2];
  memset(recs, 'X', sizeof(recs));        // no NUL anywhere
  memcpy(recs[1].cs, "UAL1\0", 5);
  memcpy(recs[1].org, "ORD\0", 4);
  memcpy(recs[1].dst, "SFO\0", 4);
  memcpy(recs[1].air, "United\0", 7);
  RouteTable t;
  routeTableInit(t, recs, 2);
  routeLoadSanitize(t, 2);
  for (int i = 0; i < t.n; i++) {
    CHECK(memchr(t.recs[i].cs, 0, sizeof(t.recs[i].cs)) != nullptr);
    CHECK(memchr(t.recs[i].org, 0, sizeof(t.recs[i].org)) != nullptr);
    CHECK(memchr(t.recs[i].dst, 0, sizeof(t.recs[i].dst)) != nullptr);
    CHECK(memchr(t.recs[i].air, 0, sizeof(t.recs[i].air)) != nullptr);
  }
  CHECK(routeFind(t, "UAL1") >= 0);
  CHECK_EQ(routeLoadSanitize(t, -3), 0);
  CHECK_EQ(routeLoadSanitize(t, 99) <= 2, true);
}

TEST(route_load_drops_invalid_and_duplicate_records) {
  RouteRec recs[5];
  memset(recs, 0, sizeof(recs));
  strcpy(recs[0].cs, "UAL1");  strcpy(recs[0].org, "ORD");
  strcpy(recs[1].cs, "");                                     // empty key
  strcpy(recs[2].cs, "ual-1");                                // not canonical
  strcpy(recs[3].cs, "UAL1");  strcpy(recs[3].org, "LAX");    // duplicate
  strcpy(recs[4].cs, "DAL9");  strcpy(recs[4].org, "ATL");
  RouteTable t;
  routeTableInit(t, recs, 5);
  CHECK_EQ(routeLoadSanitize(t, 5), 2);
  CHECK_EQ((const char*)t.recs[0].cs, "UAL1");
  CHECK_EQ((const char*)t.recs[0].org, "ORD");
  CHECK_EQ((const char*)t.recs[1].cs, "DAL9");
  CHECK(!t.dirty);
}

TEST(route_table_without_storage_is_inert) {
  RouteTable t;
  routeTableInit(t, nullptr, 192);
  CHECK(!routeStore(t, "UAL1", "ORD", "SFO", "", 0));
  CHECK_EQ(routeFind(t, "UAL1"), -1);
  CHECK_EQ(routeFind(t, ""), -1);
  CHECK(!routeFlushDue(t, 1u << 31, kFlush));
}

TEST(route_flush_deadline_survives_millis_wrap) {
  RouteRec recs[2];
  RouteTable t;
  routeTableInit(t, recs, 2);
  routeStore(t, "A1", "AAA", "BBB", "", 0xFFFFFF00u);
  CHECK(!routeFlushDue(t, 0x100u, kFlush));
  CHECK(routeFlushDue(t, 0xFFFFFF00u + kFlush, kFlush));
}

// R2-C2: forcing a NUL into each field was a repair, not a check. An all-'A'
// record -- what a torn write or a foreign file can leave -- came out of it as
// key AAAAAAAAA, route AAAA-AAAA, airline 27 x A: a "valid" route routeStore()
// could never have written (every store goes through strlcpy). The review's
// mutant removing the forcing survived because the test's only garbage record
// failed validation anyway. Heap-exact, last in the table: any read past a
// field without its NUL is an ASan report, not a silent overread.
TEST(route_load_drops_any_unterminated_field) {
  RouteRec* one = new RouteRec[1];
  memset(one, 'A', sizeof(RouteRec));
  RouteTable t;
  routeTableInit(t, one, 1);
  CHECK_EQ(routeLoadSanitize(t, 1), 0);
  CHECK_EQ(t.n, 0);
  // One full-width field is enough, whichever it is.
  for (int f = 0; f < 4; f++) {
    memset(one, 0, sizeof(RouteRec));
    memcpy(one->cs, "TST1", 5);
    memcpy(one->org, "AAA", 4);
    memcpy(one->dst, "BBB", 4);
    memcpy(one->air, "Test Air", 9);
    char* field[] = {one->cs, one->org, one->dst, one->air};
    const size_t width[] = {sizeof(one->cs), sizeof(one->org), sizeof(one->dst),
                            sizeof(one->air)};
    memset(field[f], 'C', width[f]);
    CHECK_EQ(routeLoadSanitize(t, 1), 0);
  }
  // ... and the same record, terminated, is kept.
  memset(one, 0, sizeof(RouteRec));
  memcpy(one->cs, "TST1", 5);
  memcpy(one->org, "AAA", 4);
  memcpy(one->dst, "BBB", 4);
  memcpy(one->air, "Test Air", 9);
  CHECK_EQ(routeLoadSanitize(t, 1), 1);
  delete[] one;
}

// R2-C8: a flush that could not be written stays dirty and is retried soon,
// not marked clean (rc1 lost those routes until another store re-dirtied).
TEST(route_failed_flush_stays_dirty_and_retries) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(routeStore(t, "TST1", "AAA", "BBB", "Test Air", 1000));
  const uint32_t flush = 15u * 60u * 1000u, retry = 5u * 60u * 1000u;
  const uint32_t due = 1000 + flush;
  CHECK(routeFlushDue(t, due, flush));
  routeFlushFailed(t, due, flush, retry);
  CHECK(t.dirty);
  CHECK(!routeFlushDue(t, due + 1, flush));          // not at loop rate
  CHECK(!routeFlushDue(t, due + retry - 1, flush));
  CHECK(routeFlushDue(t, due + retry, flush));
  // A success later marks it clean as usual.
  routeMarkFlushed(t);
  CHECK(!routeFlushDue(t, due + 2 * retry, flush));
}

// A retry longer than the flush period is clamped to it: never later than a
// normal flush would have been.
TEST(route_failed_flush_retry_never_later_than_a_flush) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(routeStore(t, "TST2", "AAA", "BBB", "Test Air", 0));
  const uint32_t flush = 60000, now = 100000;
  routeFlushFailed(t, now, flush, 10u * flush);
  CHECK(!routeFlushDue(t, now + flush - 1, flush));
  CHECK(routeFlushDue(t, now + flush, flush));
}
