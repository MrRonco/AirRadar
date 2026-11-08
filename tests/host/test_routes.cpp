// Host tests for logic/route_table (B7: security review C6).
#include <stdio.h>
#include <string.h>
#include "minitest.h"
#include "config.h"
#include "logic/route_table.h"

// The firmware's own timings: every scenario below is about these values.
static const RouteFlushTimes kTimes = {AR_ROUTE_FLUSH_QUIET_MS, AR_ROUTE_FLUSH_MAX_MS,
                                       AR_ROUTE_FLUSH_RETRY_MS, AR_ROUTE_FLUSH_MIN_GAP_MS};
static const uint32_t kQuiet = AR_ROUTE_FLUSH_QUIET_MS;
static const uint32_t kMax   = AR_ROUTE_FLUSH_MAX_MS;
static const uint32_t kRetry = AR_ROUTE_FLUSH_RETRY_MS;
static const uint32_t kGap   = AR_ROUTE_FLUSH_MIN_GAP_MS;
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
  routeMarkFlushed(t, 1000);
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
// AR_ROUTE_FLUSH_QUIET_MS have passed since the LAST store and
// AR_ROUTE_FLUSH_MIN_GAP_MS since the last successful flush (none yet after
// boot), or AR_ROUTE_FLUSH_MAX_MS since the first unsaved store, whichever
// comes first. A failed write retries on its own doubling timer.
// ---------------------------------------------------------------------------

// The values the scenarios are written against, known in advance (rule 27).
TEST(route_flush_timings_are_the_documented_ones) {
  CHECK_EQ(kQuiet, 15u * kMin);
  CHECK_EQ(kGap, 60u * kMin);
  CHECK_EQ(kMax, 4u * kHour);
  CHECK_EQ(kRetry, 5u * kMin);
  CHECK_EQ(kEvery, 9000u);
  CHECK(kRetry <= kQuiet && kQuiet <= kGap && kGap <= kMax);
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
    if (writeOk) routeMarkFlushed(t, now);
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
// timer started by the first store (dd6375d) would fire 9:54 early. No flush
// yet since boot, so the minimum gap does not hold it.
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

// Review M1. Sparse traffic: a new route every 20 min. With the quiet rule
// alone each store is followed by 15 min of quiet, so it flushed at 0:15,
// 0:35, 0:55, ... -- 13 stalls in 4:15, three an hour, the rc2 shake again.
// With the gap, the first (no flush since boot) is at 0:15 and each later one
// waits for 60 min after it: exactly 0:15, 1:15, 2:15, 3:15 and 4:15.
static void checkSparseTraffic(uint32_t start) {
  Table x;
  tableInit(x);
  const uint32_t every = 20 * kMin;                   // 13 stores, 0:00 .. 4:00
  const Flushes f = drive(x.t, start, 4 * kHour, every, 5 * kHour, true);
  CHECK_EQ(f.n, 5);
  const uint32_t want[5] = {15 * kMin, 75 * kMin, 135 * kMin, 195 * kMin, 255 * kMin};
  for (int i = 0; i < 5 && i < f.n; i++) CHECK_EQ(f.at[i], want[i]);
  CHECK(!x.t.dirty);
}
TEST(route_flush_sparse_traffic_at_most_one_per_gap) {
  checkSparseTraffic(0);
  checkSparseTraffic(0xFFFFFFFFu - 2 * kHour);       // wraps in the middle
  // At the edge: one store 20 min after a flush; quiet at +35:00, held to +60:00.
  Table x;
  tableInit(x);
  storeNew(x.t, 0);
  CHECK(routeFlushDue(x.t, kQuiet, kTimes));
  routeMarkFlushed(x.t, kQuiet);
  storeNew(x.t, kQuiet + 20 * kMin);
  CHECK(!routeFlushDue(x.t, kQuiet + 35 * kMin, kTimes));    // quiet, but inside the gap
  CHECK(!routeFlushDue(x.t, kQuiet + kGap - 1, kTimes));
  CHECK(routeFlushDue(x.t, kQuiet + kGap, kTimes));
  // A store after the gap has passed flushes on the quiet period alone.
  routeMarkFlushed(x.t, kQuiet + kGap);
  storeNew(x.t, kQuiet + kGap + 2 * kHour);
  CHECK(!routeFlushDue(x.t, kQuiet + kGap + 2 * kHour + kQuiet - 1, kTimes));
  CHECK(routeFlushDue(x.t, kQuiet + kGap + 2 * kHour + kQuiet, kTimes));
}

// The gap counts only SUCCESSFUL flushes: a failure leaves the last good one
// where it was, and the boot state (none yet) does not hold the first flush.
TEST(route_flush_gap_runs_from_the_last_successful_flush) {
  Table x;
  tableInit(x);
  storeNew(x.t, 0);
  CHECK(routeFlushDue(x.t, kQuiet, kTimes));          // first since boot: quiet alone
  routeFlushFailed(x.t, kQuiet);
  CHECK(routeFlushDue(x.t, kQuiet + kRetry, kTimes)); // the retry is not held by a gap
  routeMarkFlushed(x.t, kQuiet + kRetry);
  storeNew(x.t, kQuiet + kRetry + 1000);
  CHECK(!routeFlushDue(x.t, kQuiet + kRetry + kGap - 1, kTimes));
  CHECK(routeFlushDue(x.t, kQuiet + kRetry + kGap, kTimes));
}

// A failed write (R2-C8) retries on its own timer: 5 min after the first
// failure, then doubling -- 10, 20, 40, 80, 160 min -- and capped at the 4 h
// bound (review L2: a dead partition must not cost a stall every 5 min
// forever). Neither the quiet period, the gap nor the bound moves it: stores
// that keep the quiet period from arriving cannot push it later, and a bound
// long since passed cannot make it due on the next pass.
TEST(route_failed_flush_retries_back_off_to_the_bound) {
  Table x;
  tableInit(x);
  // Steady traffic for 24 h, every write failing. The first attempt is the
  // 4 h bound; the retries follow at +5, +10, +20, +40, +80, +160, then +240.
  const Flushes f = drive(x.t, 0, 24 * kHour, kEvery, 24 * kHour, false);
  const uint32_t gaps[] = {5 * kMin, 10 * kMin, 20 * kMin, 40 * kMin, 80 * kMin,
                           160 * kMin, 240 * kMin, 240 * kMin, 240 * kMin};
  // 4:00 4:05 4:15 4:35 5:15 6:35 9:15 13:15 17:15 21:15
  CHECK_EQ(f.n, 10);
  if (f.n == 10) {
    CHECK_EQ(f.at[0], kMax);
    for (int i = 1; i < 10; i++) CHECK_EQ(f.at[i] - f.at[i - 1], gaps[i - 1]);
    CHECK_EQ(f.at[9], 21 * kHour + 15 * kMin);
  }
  CHECK(x.t.dirty);
  // A success resets the backoff: the next failure retries after 5 min again.
  const uint32_t ok = 24 * kHour + 1;
  routeMarkFlushed(x.t, ok);
  storeNew(x.t, ok + 2 * kHour);
  const uint32_t due = ok + 2 * kHour + kQuiet;
  CHECK(routeFlushDue(x.t, due, kTimes));
  routeFlushFailed(x.t, due);
  CHECK(!routeFlushDue(x.t, due + kRetry - 1, kTimes));
  CHECK(routeFlushDue(x.t, due + kRetry, kTimes));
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
  // Failing again re-arms from the new failure, doubled.
  routeFlushFailed(x.t, due + kRetry);
  CHECK(!routeFlushDue(x.t, due + kRetry + 2 * kRetry - 1, kTimes));
  CHECK(routeFlushDue(x.t, due + kRetry + 2 * kRetry, kTimes));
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
// than the quiet period is clamped to it, and the backoff stops at the bound.
TEST(route_failed_flush_retry_never_later_than_a_flush) {
  RouteRec recs[4];
  RouteTable t;
  routeTableInit(t, recs, 4);
  CHECK(routeStore(t, "TST2", "AAA", "BBB", "Test Air", 0));
  const RouteFlushTimes slow = {60000, 150000, 10u * 60000u, 60000};
  uint32_t now = 100000;
  routeFlushFailed(t, now);
  CHECK(!routeFlushDue(t, now + 60000 - 1, slow));
  CHECK(routeFlushDue(t, now + 60000, slow));
  now += 60000;
  routeFlushFailed(t, now);                           // doubled: 120 s
  CHECK(!routeFlushDue(t, now + 120000 - 1, slow));
  CHECK(routeFlushDue(t, now + 120000, slow));
  now += 120000;
  routeFlushFailed(t, now);                           // 240 s, capped at the 150 s bound
  CHECK(!routeFlushDue(t, now + 150000 - 1, slow));
  CHECK(routeFlushDue(t, now + 150000, slow));
  // Even the first wait is capped at the bound when the quiet period exceeds
  // it (config.h's static_assert rules that out; the logic does not rely on it).
  RouteRec r2[2];
  RouteTable u;
  routeTableInit(u, r2, 2);
  CHECK(routeStore(u, "TST4", "AAA", "BBB", "", 0));
  const RouteFlushTimes odd = {200000, 150000, 600000, 60000};
  routeFlushFailed(u, 1000);
  CHECK(!routeFlushDue(u, 1000 + 150000 - 1, odd));
  CHECK(routeFlushDue(u, 1000 + 150000, odd));
}

// Review I1: the contract on its own, which no firmware path reaches today
// (a flush is attempted only while dirty). A failure on a clean table still
// leaves it dirty and due for a retry.
TEST(route_failed_flush_on_a_clean_table_is_dirty_and_due) {
  RouteRec recs[2];
  RouteTable t;
  routeTableInit(t, recs, 2);
  CHECK(routeStore(t, "TST3", "AAA", "BBB", "", 0));
  routeMarkFlushed(t, 0);
  routeFlushFailed(t, 5);
  CHECK(t.dirty);
  CHECK(routeFlushDue(t, 5 + kRetry, kTimes));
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
  // A short burst an hour after that one: the quiet period runs from its
  // last store (the gap has passed).
  const uint32_t burst = again + kMax + kHour;
  const uint32_t span = 66 * kEvery;                  // last store at 9:54
  const Flushes h = drive(x.t, burst, span, kEvery, span + kQuiet, true);
  CHECK_EQ(h.n, 1);
  if (h.n >= 1) CHECK_EQ(h.at[0], span + kQuiet);
  // And after a failed flush that later succeeded, a new store is a fresh start.
  const uint32_t b2 = burst + 2 * kHour;
  storeNew(x.t, b2);
  CHECK(routeFlushDue(x.t, b2 + kQuiet, kTimes));
  routeFlushFailed(x.t, b2 + kQuiet);
  routeMarkFlushed(x.t, b2 + kQuiet + kRetry);
  const uint32_t b3 = b2 + 3 * kHour;
  storeNew(x.t, b3);
  CHECK(!routeFlushDue(x.t, b3 + kRetry, kTimes));    // no stale retry
  CHECK(!routeFlushDue(x.t, b3 + kQuiet - 1, kTimes));
  CHECK(routeFlushDue(x.t, b3 + kQuiet, kTimes));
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

// A table loaded from flash is clean, with no retry pending and no backoff.
TEST(route_flush_load_clears_a_pending_retry) {
  Table x;
  tableInit(x);
  storeNew(x.t, 0);
  routeFlushFailed(x.t, kQuiet);
  routeFlushFailed(x.t, kQuiet + kRetry);
  CHECK_EQ(routeLoadSanitize(x.t, x.t.n), 1);
  CHECK(!x.t.dirty);
  CHECK(!routeFlushDue(x.t, kQuiet + kRetry, kTimes));
  storeNew(x.t, kHour);
  CHECK(!routeFlushDue(x.t, kHour + kRetry, kTimes));
  CHECK(routeFlushDue(x.t, kHour + kQuiet, kTimes));
  routeFlushFailed(x.t, kHour + kQuiet);
  CHECK(routeFlushDue(x.t, kHour + kQuiet + kRetry, kTimes));   // 5 min, not 20
}

// Review L1: one clock. A store is stamped millis() while the flush stage
// polls with the loop's `now`, taken earlier; were the apply ever moved ahead
// of the flush, a stamp a few ms AHEAD of now read as ~49.7 days old and the
// table flushed in the very pass of its first store. A stamp ahead by up to
// the same-pass skew counts as no time elapsed.
TEST(route_flush_store_stamped_ahead_of_the_poll_is_not_old) {
  Table x;
  tableInit(x);
  storeNew(x.t, 1020);                                // after the poll's now
  CHECK(!routeFlushDue(x.t, 1000, kTimes));
  CHECK(!routeFlushDue(x.t, 1020 + kQuiet - 1, kTimes));
  CHECK(routeFlushDue(x.t, 1020 + kQuiet, kTimes));
  // The same at the wrap, and for a flush and a failure stamped ahead.
  Table y;
  tableInit(y);
  storeNew(y.t, 5);
  CHECK(!routeFlushDue(y.t, 0xFFFFFFF0u, kTimes));
  routeMarkFlushed(y.t, kHour + 20);
  storeNew(y.t, kHour);                               // stamped before the flush note
  CHECK(!routeFlushDue(y.t, kHour + kQuiet, kTimes)); // the gap still holds it
  CHECK(routeFlushDue(y.t, kHour + 20 + kGap, kTimes));
  routeFlushFailed(y.t, kHour + 20 + kGap + 30);
  CHECK(!routeFlushDue(y.t, kHour + 20 + kGap, kTimes));
}

// Review M2: a user-initiated reboot writes a dirty table first, whatever
// the timers say; a clean one is left alone.
TEST(route_flush_now_needed_only_when_dirty) {
  Table x;
  tableInit(x);
  CHECK(!routeFlushNowNeeded(x.t));
  storeNew(x.t, 0);
  CHECK(routeFlushNowNeeded(x.t));
  CHECK(!routeFlushDue(x.t, 1, kTimes));              // not due: the reboot does not care
  routeMarkFlushed(x.t, 1);
  CHECK(!routeFlushNowNeeded(x.t));
  routeFlushFailed(x.t, 2);
  CHECK(routeFlushNowNeeded(x.t));
  RouteTable none;
  routeTableInit(none, nullptr, 192);
  CHECK(!routeFlushNowNeeded(none));
}
