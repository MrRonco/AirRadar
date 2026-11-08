// Host tests for logic/route_table (B7: security review C6).
#include <stdio.h>
#include <string.h>
#include "minitest.h"
#include "config.h"
#include "logic/route_table.h"

// The firmware's own timings: every scenario below is about these values.
static const RouteFlushTimes kTimes = {AR_ROUTE_FLUSH_QUIET_MS, AR_ROUTE_FLUSH_MAX_MS,
                                       AR_ROUTE_FLUSH_RETRY_MS};
static const uint32_t kQuiet = AR_ROUTE_FLUSH_QUIET_MS;
static const uint32_t kMax   = AR_ROUTE_FLUSH_MAX_MS;
static const uint32_t kRetry = AR_ROUTE_FLUSH_RETRY_MS;
static const uint32_t kEvery = AR_POLL_ROUTE_MS;          // the route walk: one lookup per 9 s
static const uint32_t kMin   = 60u * 1000u;
static const uint32_t kHour  = 60u * kMin;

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
  CHECK(!routeFlushDue(t, 1u << 31, kTimes));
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


// ---------------------------------------------------------------------------
// The flush schedule (rule 22: every /rt/tbl write is a 300-345 ms stall with
// zero pixels flushed, and the whole screen shakes).
//
// v7.2.6 flushed only after 15 min with no new route: in steady traffic it
// never wrote, and v7.2.1 measured rtcache stalls at zero over 7.6 h. v7.3.0
// (C6) timed the 15 min from the FIRST unsaved store instead, which is a flush
// every 15 min all day long -- the rc2 regression. The rule now: due once
// AR_ROUTE_FLUSH_QUIET_MS have passed since the LAST store, or
// AR_ROUTE_FLUSH_MAX_MS since the first unsaved one, whichever comes first.
// ---------------------------------------------------------------------------

// The values the scenarios are written against, known in advance (rule 27).
TEST(route_flush_timings_are_the_documented_ones) {
  CHECK_EQ(kQuiet, 15u * kMin);
  CHECK_EQ(kMax, 4u * kHour);
  CHECK_EQ(kRetry, 5u * kMin);
  CHECK_EQ(kEvery, 9000u);
  CHECK(kRetry <= kQuiet && kQuiet <= kMax);
}

// Drives the table the way loop() does, one millisecond per pass: from
// startMs, a NEW callsign is stored every storeEveryMs for storeSpanMs
// (inclusive), and routeFlushDue() is polled on every millisecond up to
// startMs + runMs (inclusive) -- store first, then poll, as in one pass. A due
// flush is taken at once: writeOk marks it flushed, otherwise routeFlushFailed().
// Times are offsets from startMs, so a run across the millis() wrap reads the
// same as one from zero.
struct Flushes { int n; uint32_t at[64]; };
static unsigned s_seq = 0;

static void storeNew(RouteTable& t, uint32_t nowMs) {
  char key[10];
  snprintf(key, sizeof(key), "R%u", ++s_seq);
  CHECK(routeStore(t, key, "AAA", "BBB", "", nowMs));
}

static Flushes drive(RouteTable& t, uint32_t startMs, uint32_t storeSpanMs,
                     uint32_t storeEveryMs, uint32_t runMs, bool writeOk) {
  Flushes f = {0, {0}};
  for (uint32_t d = 0; d <= runMs; d++) {
    const uint32_t now = startMs + d;
    if (storeEveryMs && d <= storeSpanMs && d % storeEveryMs == 0) storeNew(t, now);
    if (!routeFlushDue(t, now, kTimes)) continue;
    if (f.n < 64) f.at[f.n] = d;
    f.n++;
    if (writeOk) routeMarkFlushed(t);
    else routeFlushFailed(t, now);
  }
  return f;
}

struct Table { RouteRec recs[192]; RouteTable t; };
static void tableInit(Table& x) { routeTableInit(x.t, x.recs, 192); }

// Steady traffic: a new route every 9 s for two hours is never due. dd6375d
// was due at 15:00, 30:00, ... -- eight stalls.
static void checkSteadyTwoHours(uint32_t start) {
  Table x;
  tableInit(x);
  const Flushes f = drive(x.t, start, 2 * kHour, kEvery, 2 * kHour, true);
  CHECK_EQ(f.n, 0);
  CHECK(x.t.dirty);
}
TEST(route_flush_steady_traffic_two_hours_never_due) {
  checkSteadyTwoHours(0);
  checkSteadyTwoHours(123456789u);
  checkSteadyTwoHours(0xFFFFFFFFu - kHour);          // millis() wraps at 1 h in
}

// Steady traffic for 4 h + 1 store (1,601 stores, the last at 4:00:00.000):
// exactly one flush, at the 4 h bound to the millisecond.
static void checkFourHourBound(uint32_t start) {
  Table x;
  tableInit(x);
  CHECK_EQ(kMax % kEvery, 0u);                        // so a store lands ON the bound
  const Flushes f = drive(x.t, start, kMax, kEvery, kMax, true);
  CHECK_EQ(f.n, 1);
  if (f.n >= 1) CHECK_EQ(f.at[0], kMax);
  CHECK(!x.t.dirty);
  // ... and nothing is left to write once the stores stop.
  const Flushes g = drive(x.t, start + kMax + 1, 0, 0, kQuiet + kMax, true);
  CHECK_EQ(g.n, 0);
}
TEST(route_flush_steady_traffic_due_at_the_four_hour_bound) {
  checkFourHourBound(0);
  checkFourHourBound(0xFFFFFFFFu - 2 * kHour);       // wraps half way
}

// The quiet period runs from the LAST store: due at exactly 15:00 after it,
// not at 14:59.999. Ten minutes of stores first (67, the last at 9:54), so a
// timer started by the first store (dd6375d) would fire 9:54 early.
static void checkQuietFromLastStore(uint32_t start) {
  Table x;
  tableInit(x);
  const uint32_t span = 66 * kEvery;                  // last store at 9:54
  const Flushes f = drive(x.t, start, span, kEvery, span, true);
  CHECK_EQ(f.n, 0);
  const uint32_t last = start + span;
  CHECK(!routeFlushDue(x.t, last + kQuiet - 1000, kTimes));   // 14:59
  CHECK(!routeFlushDue(x.t, last + kQuiet - 1, kTimes));      // 14:59.999
  CHECK(routeFlushDue(x.t, last + kQuiet, kTimes));           // 15:00
  // Polled through it: one flush, at exactly last + 15:00.
  const Flushes g = drive(x.t, last + 1, 0, 0, kQuiet + kMin, true);
  CHECK_EQ(g.n, 1);
  if (g.n >= 1) CHECK_EQ(g.at[0] + 1, kQuiet);
}
TEST(route_flush_due_fifteen_minutes_after_the_last_store) {
  checkQuietFromLastStore(0);
  checkQuietFromLastStore(0xFFFFFFFFu - 12 * kMin);  // the quiet period spans the wrap
  // A single store is the degenerate case: first and last are the same.
  Table x;
  tableInit(x);
  storeNew(x.t, 5000);
  CHECK(!routeFlushDue(x.t, 5000 + kQuiet - 1, kTimes));
  CHECK(routeFlushDue(x.t, 5000 + kQuiet, kTimes));
}

// A failed write (R2-C8) is retried exactly AR_ROUTE_FLUSH_RETRY_MS later,
// every time. Neither timer moves it: stores that keep the quiet period from
// arriving cannot push it later, and a 4 h bound long since passed cannot
// make it due on the next pass (a loop-rate retry is a stall per pass).
TEST(route_failed_flush_retries_exactly_after_the_retry_period) {
  Table x;
  tableInit(x);
  // Steady traffic for 5 h, every write failing: the first attempt is the 4 h
  // bound, then one every 5 min -- 12 more by 5:00:00.
  const Flushes f = drive(x.t, 0, 5 * kHour, kEvery, 5 * kHour, false);
  CHECK_EQ(f.n, 13);
  if (f.n == 13) {
    CHECK_EQ(f.at[0], kMax);
    for (int i = 1; i < 13; i++) CHECK_EQ(f.at[i] - f.at[i - 1], kRetry);
  }
  CHECK(x.t.dirty);
  // The last failure was at 5:00:00. The next try is at 5:05:00, not before,
  // with or without stores in between...
  const uint32_t failed = 5 * kHour;
  CHECK(!routeFlushDue(x.t, failed + 1, kTimes));
  storeNew(x.t, failed + 2 * kMin);
  CHECK(!routeFlushDue(x.t, failed + kRetry - 1, kTimes));
  CHECK(routeFlushDue(x.t, failed + kRetry, kTimes));
  // ... and when that one succeeds the table is clean, and quiet.
  routeMarkFlushed(x.t);
  CHECK(!x.t.dirty);
  const Flushes g = drive(x.t, failed + kRetry + 1, 0, 0, kMax + kQuiet, true);
  CHECK_EQ(g.n, 0);
}

// A failure on the quiet path retries on the same 5 min, and a store made
// while a retry is pending neither delays it nor turns it into a quiet wait.
TEST(route_failed_quiet_flush_retries_and_a_store_does_not_delay_it) {
  Table x;
  tableInit(x);
  storeNew(x.t, 1000);
  const uint32_t due = 1000 + kQuiet;
  CHECK(routeFlushDue(x.t, due, kTimes));
  routeFlushFailed(x.t, due);
  CHECK(x.t.dirty);
  CHECK(!routeFlushDue(x.t, due, kTimes));            // not the same pass
  CHECK(!routeFlushDue(x.t, due + 1, kTimes));        // not at loop rate
  storeNew(x.t, due + kRetry - 10);                   // would restart a quiet wait
  CHECK(!routeFlushDue(x.t, due + kRetry - 1, kTimes));
  CHECK(routeFlushDue(x.t, due + kRetry, kTimes));
  // Failing again re-arms from the new failure, not from the first.
  routeFlushFailed(x.t, due + kRetry);
  CHECK(!routeFlushDue(x.t, due + 2 * kRetry - 1, kTimes));
  CHECK(routeFlushDue(x.t, due + 2 * kRetry, kTimes));
  // Across the wrap as well.
  Table y;
  tableInit(y);
  const uint32_t at = 0xFFFFFFFFu - 1000;
  storeNew(y.t, at - kQuiet);
  CHECK(routeFlushDue(y.t, at, kTimes));
  routeFlushFailed(y.t, at);
  CHECK(!routeFlushDue(y.t, at + kRetry - 1, kTimes));
  CHECK(routeFlushDue(y.t, at + kRetry, kTimes));
}

// A retry is never later than the flush it replaces: a retry period longer
// than the quiet period is clamped to it.
TEST(route_failed_flush_retry_never_later_than_a_flush) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(routeStore(t, "TST2", "AAA", "BBB", "Test Air", 0));
  const RouteFlushTimes slow = {60000, 4u * 60000u, 10u * 60000u};
  const uint32_t now = 100000;
  routeFlushFailed(t, now);
  CHECK(!routeFlushDue(t, now + 60000 - 1, slow));
  CHECK(routeFlushDue(t, now + 60000, slow));
}

// After a flush, the next store starts BOTH timers again: the quiet period
// from the latest store and the 4 h bound from the first one after the flush.
TEST(route_flush_store_after_a_flush_restarts_both_timers) {
  Table x;
  tableInit(x);
  const Flushes f = drive(x.t, 0, kMax, kEvery, kMax, true);
  CHECK_EQ(f.n, 1);                                   // the 4 h bound
  // Steady traffic resumes an hour later: the bound is 4 h from ITS first
  // store, not from the old one and not 15 min after the flush.
  const uint32_t again = kMax + kHour;
  const Flushes g = drive(x.t, again, kMax, kEvery, kMax, true);
  CHECK_EQ(g.n, 1);
  if (g.n >= 1) CHECK_EQ(g.at[0], kMax);
  // A short burst after that one: the quiet period runs from its last store.
  const uint32_t burst = again + kMax + kHour;
  const uint32_t span = 66 * kEvery;                  // last store at 9:54
  const Flushes h = drive(x.t, burst, span, kEvery, span + kQuiet, true);
  CHECK_EQ(h.n, 1);
  if (h.n >= 1) CHECK_EQ(h.at[0], span + kQuiet);
  // And after a failed flush that later succeeded, a new store is a fresh start.
  storeNew(x.t, burst + kHour);
  CHECK(routeFlushDue(x.t, burst + kHour + kQuiet, kTimes));
  routeFlushFailed(x.t, burst + kHour + kQuiet);
  routeMarkFlushed(x.t);
  storeNew(x.t, burst + 2 * kHour);
  CHECK(!routeFlushDue(x.t, burst + 2 * kHour + kRetry, kTimes));   // no stale retry
  CHECK(!routeFlushDue(x.t, burst + 2 * kHour + kQuiet - 1, kTimes));
  CHECK(routeFlushDue(x.t, burst + 2 * kHour + kQuiet, kTimes));
}

// An identical re-store (a cache hit) is not a store: it must not restart the
// quiet period, or every cache hit would postpone the save.
TEST(route_flush_identical_restore_does_not_extend_the_quiet_period) {
  Table x;
  tableInit(x);
  CHECK(routeStore(x.t, "UAL1", "ORD", "SFO", "United", 0));
  CHECK(!routeStore(x.t, "UAL1", "ORD", "SFO", "United", 10 * kMin));
  CHECK(routeFlushDue(x.t, kQuiet, kTimes));
}

// A table loaded from flash is clean, with no retry pending.
TEST(route_flush_load_clears_a_pending_retry) {
  Table x;
  tableInit(x);
  storeNew(x.t, 0);
  routeFlushFailed(x.t, kQuiet);
  CHECK_EQ(routeLoadSanitize(x.t, x.t.n), 1);
  CHECK(!x.t.dirty);
  CHECK(!routeFlushDue(x.t, kQuiet + kRetry, kTimes));
  storeNew(x.t, kHour);
  CHECK(!routeFlushDue(x.t, kHour + kRetry, kTimes));
  CHECK(routeFlushDue(x.t, kHour + kQuiet, kTimes));
}
