// Host tests for logic/heap_trap (rule 44): the dip episode, the
// failed-allocation ring, the watermark log and the console text.
//
// Every expected value is written out, not derived from the code under test
// (rule 27): a test that computes its expectation with the same formula
// cannot fail.
#include "minitest.h"
#include "logic/heap_trap.h"
#include "logic/web_policy.h"
#include <cstring>
#include <string>

namespace {
// Threshold 16 K, hysteresis 4 K (re-arm at 20,480), deeper step 4 K,
// three captures an episode: the shipped constants, spelled out.
HeapDip dipFresh() {
  HeapDip d;
  heapDipInit(&d, 16384, 4096, 4096, 3);
  return d;
}
bool has(const std::string& s, const char* needle) { return s.find(needle) != std::string::npos; }
std::string fmtFail(const HeapFailRec& r) {
  char b[256];
  heapTrapFormatFail(b, sizeof b, &r);
  return b;
}
std::string snapLine(const HeapSnap& s, unsigned i) {
  char b[256];
  size_t n = heapTrapFormatSnapLine(b, sizeof b, &s, i);
  return n ? std::string(b) : std::string();
}
HeapSnap snapFixture() {
  HeapSnap s;
  std::memset(&s, 0, sizeof s);
  s.episode = 1; s.index = 1; s.ms = 71234;
  s.freeInt = 15872; s.largestInt = 9216; s.minInt = 15104; s.freePsram = 6123456;
  s.busy = HT_BUSY_FEEDER | HT_BUSY_ROUTE | HT_BUSY_ISS;
  s.tlsHolder = 1; s.tlsYield = 0; s.tlsConn = 592;
  s.loopStage = 1;              // ST_WEB
  s.webRoute = WR_METRICS;
  s.sockets = 5; s.socketsMax = 16;
  s.taskCount = 3; s.taskShown = 3;
  heapTrapCopyName(s.tasks[0].name, sizeof s.tasks[0].name, "loopTask");
  s.tasks[0].hwm = 5120; s.tasks[0].state = 0; s.tasks[0].prio = 1; s.tasks[0].core = 1;
  heapTrapCopyName(s.tasks[1].name, sizeof s.tasks[1].name, "route");
  s.tasks[1].hwm = 4321; s.tasks[1].state = 2; s.tasks[1].prio = 1; s.tasks[1].core = 0;
  heapTrapCopyName(s.tasks[2].name, sizeof s.tasks[2].name, "tiT");
  s.tasks[2].hwm = 1800; s.tasks[2].state = 1; s.tasks[2].prio = 18; s.tasks[2].core = -1;
  s.tasks[2].extStack = 1;
  return s;
}
}  // namespace

// ------------------------------------------------------------- dip episode

TEST(heaptrap_normal_soak_lows_never_trip) {
  // RC7's normal floor was 26,344 during TLS fetches; 16,384 is the threshold.
  HeapDip d = dipFresh();
  const uint32_t samples[] = {152300, 137256, 41492, 27052, 26344, 16384, 152230};
  uint32_t t = 1000;
  for (uint32_t f : samples) CHECK_EQ((int)heapDipStep(&d, f, t += 2), (int)HDE_NONE);
  CHECK_EQ(d.episodes, 0u);
  CHECK_EQ(d.lastLow, 0u);
  CHECK(!d.below);
}

TEST(heaptrap_rc7_dip_is_one_episode_with_its_low) {
  // The RC7 reading: 26,344 then 744 inside one window, back to ~152 K.
  HeapDip d = dipFresh();
  CHECK_EQ((int)heapDipStep(&d, 26344, 100), (int)HDE_NONE);
  CHECK_EQ((int)heapDipStep(&d, 15000, 101), (int)HDE_ENTER);
  CHECK_EQ(d.episodes, 1u);                        // airradar_heap_dips_total moves at ENTER
  CHECK_EQ(d.lastLow, 15000u);                     // ...and the low with it
  heapDipSnapTaken(&d, 15000);
  CHECK_EQ((int)heapDipStep(&d, 744, 102), (int)HDE_DEEPER);
  CHECK_EQ(d.lastLow, 744u);
  heapDipSnapTaken(&d, 744);
  CHECK_EQ((int)heapDipStep(&d, 9000, 103), (int)HDE_NONE);
  CHECK_EQ(d.lastLow, 744u);                       // a rise never raises the low
  CHECK_EQ((int)heapDipStep(&d, 152000, 500), (int)HDE_RECOVER);
  CHECK_EQ(d.episodes, 1u);
  CHECK_EQ(d.lastLow, 744u);                       // kept after the episode for /metrics
  CHECK_EQ(d.lastDurMs, 399u);                     // 101 -> 500
  CHECK_EQ(d.lastSamples, 4u);                     // 101, 102, 103 and 500
  CHECK(!d.below);
}

TEST(heaptrap_threshold_is_strict) {
  HeapDip d = dipFresh();
  CHECK_EQ((int)heapDipStep(&d, 16384, 1), (int)HDE_NONE);
  CHECK_EQ((int)heapDipStep(&d, 16383, 2), (int)HDE_ENTER);
}

TEST(heaptrap_hysteresis_keeps_a_hovering_dip_one_episode) {
  HeapDip d = dipFresh();
  CHECK_EQ((int)heapDipStep(&d, 15000, 10), (int)HDE_ENTER);
  heapDipSnapTaken(&d, 15000);
  CHECK_EQ((int)heapDipStep(&d, 17000, 11), (int)HDE_NONE);   // above 16 K, below 20 K
  CHECK_EQ((int)heapDipStep(&d, 15500, 12), (int)HDE_NONE);   // not a second ENTER
  CHECK_EQ((int)heapDipStep(&d, 20479, 13), (int)HDE_NONE);   // one byte short of re-arm
  CHECK_EQ(d.episodes, 1u);
  CHECK_EQ((int)heapDipStep(&d, 20480, 14), (int)HDE_RECOVER);
  CHECK_EQ((int)heapDipStep(&d, 20480, 15), (int)HDE_NONE);   // a recovery is reported once
  CHECK_EQ((int)heapDipStep(&d, 12000, 16), (int)HDE_ENTER);  // re-armed: a new episode
  CHECK_EQ(d.episodes, 2u);
  CHECK_EQ(d.lastLow, 12000u);                     // the new episode's low, not the old one
}

TEST(heaptrap_deeper_needs_the_step_a_taken_capture_and_a_budget) {
  HeapDip d = dipFresh();
  CHECK_EQ((int)heapDipStep(&d, 16000, 1), (int)HDE_ENTER);
  // ENTER was not taken (slot busy): DEEPER asks again as soon as it can,
  // measured from the threshold rather than from a capture that never was.
  CHECK_EQ((int)heapDipStep(&d, 15900, 2), (int)HDE_DEEPER);
  heapDipSnapTaken(&d, 15900);
  CHECK_EQ(d.snaps, 1);
  CHECK_EQ((int)heapDipStep(&d, 11805, 3), (int)HDE_NONE);    // 4,095 below: not yet
  CHECK_EQ((int)heapDipStep(&d, 11804, 4), (int)HDE_DEEPER);  // 4,096 below
  CHECK_EQ((int)heapDipStep(&d, 11000, 5), (int)HDE_DEEPER);  // not taken: asks again
  heapDipSnapTaken(&d, 11000);
  CHECK_EQ((int)heapDipStep(&d, 6904, 6), (int)HDE_DEEPER);
  heapDipSnapTaken(&d, 6904);
  CHECK_EQ(d.snaps, 3);
  CHECK_EQ((int)heapDipStep(&d, 100, 7), (int)HDE_NONE);      // three captures is the budget
  CHECK_EQ(d.lastLow, 100u);
  CHECK_EQ((int)heapDipStep(&d, 30000, 8), (int)HDE_RECOVER);
  CHECK_EQ((int)heapDipStep(&d, 15000, 9), (int)HDE_ENTER);   // the budget is per episode
  heapDipSnapTaken(&d, 15000);
  CHECK_EQ(d.snaps, 1);
}

TEST(heaptrap_duration_survives_millis_wrap) {
  HeapDip d = dipFresh();
  CHECK_EQ((int)heapDipStep(&d, 1000, 0xFFFFFFF0u), (int)HDE_ENTER);
  CHECK_EQ((int)heapDipStep(&d, 90000, 0x00000010u), (int)HDE_RECOVER);
  CHECK_EQ(d.lastDurMs, 32u);
  CHECK_EQ(d.lastSamples, 2u);
}

TEST(heaptrap_degenerate_parameters) {
  HeapDip d;
  heapDipInit(&d, 0, 4096, 4096, 3);               // threshold 0: nothing is below it
  CHECK_EQ((int)heapDipStep(&d, 0, 1), (int)HDE_NONE);
  heapDipInit(&d, 0xFFFFF000u, 0x10000u, 0, 0);    // re-arm saturates instead of wrapping
  CHECK_EQ(d.rearmAt, 0xFFFFFFFFu);
  CHECK_EQ((int)heapDipStep(&d, 5, 1), (int)HDE_ENTER);
  CHECK_EQ((int)heapDipStep(&d, 4, 2), (int)HDE_NONE);        // no capture budget: no DEEPER
  CHECK_EQ((int)heapDipStep(&d, 0xFFFFFFFFu, 3), (int)HDE_RECOVER);
}

TEST(heaptrap_slot_counts_only_a_lost_capture_that_had_to_be_kept) {
  uint32_t ov = 0;
  CHECK(heapTrapSlotOffer(true, true, &ov));
  CHECK(heapTrapSlotOffer(true, false, &ov));
  CHECK_EQ(ov, 0u);
  CHECK(!heapTrapSlotOffer(false, false, &ov));    // a DEEPER retry: skipped, not lost
  CHECK_EQ(ov, 0u);
  CHECK(!heapTrapSlotOffer(false, true, &ov));     // an episode's edge or end: lost
  CHECK(!heapTrapSlotOffer(false, true, &ov));
  CHECK_EQ(ov, 2u);                                // airradar_heaptrap_overflow_total moves
}

// ----------------------------------------------------- failed allocations

TEST(heaptrap_ring_keeps_records_in_order_and_counts_them) {
  HeapFailRing r;
  heapFailRingInit(&r);
  CHECK_EQ(r.total, 0u);
  CHECK_EQ(r.lastSize, 0u);
  CHECK(heapFailPush(&r, 61234, 1048576, 0x804, 13824, 7168, "heap_caps_malloc", "loopTask", false));
  CHECK(heapFailPush(&r, 61300, 1600, 0x1800, 13000, 6000, nullptr, "wifi", false));
  CHECK_EQ(r.total, 2u);                           // airradar_alloc_failed_total
  CHECK_EQ(r.lastSize, 1600u);                     // airradar_alloc_failed_last_size
  CHECK_EQ(r.overflow, 0u);
  HeapFailRec a;
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ(a.ms, 61234u);
  CHECK_EQ(a.size, 1048576u);
  CHECK_EQ(a.caps, 0x804u);
  CHECK_EQ(a.freeInt, 13824u);
  CHECK_EQ(a.largestInt, 7168u);
  CHECK_EQ(a.func, "heap_caps_malloc");
  CHECK_EQ((const char*)a.task, "loopTask");
  CHECK_EQ((int)a.isr, 0);
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((const char*)a.task, "wifi");
  CHECK(a.func == nullptr);
  CHECK(!heapFailPop(&r, &a));
  CHECK_EQ(r.total, 2u);                           // popping never changes the counts
}

TEST(heaptrap_full_ring_drops_the_newest_and_counts_it) {
  HeapFailRing r;
  heapFailRingInit(&r);
  for (uint32_t i = 0; i < 8; ++i)
    CHECK(heapFailPush(&r, i, 100 + i, 0x800, 0, 0, nullptr, "t", false));
  CHECK(!heapFailPush(&r, 8, 999, 0x800, 0, 0, nullptr, "late", false));
  CHECK(!heapFailPush(&r, 9, 998, 0x800, 0, 0, nullptr, "later", false));
  CHECK_EQ(r.overflow, 2u);                        // airradar_heaptrap_overflow_total's ring half
  CHECK_EQ(r.total, 10u);                          // a dropped failure is still a failure
  CHECK_EQ(r.lastSize, 998u);
  HeapFailRec a;
  for (uint32_t i = 0; i < 8; ++i) {
    CHECK(heapFailPop(&r, &a));
    CHECK_EQ(a.size, 100 + i);                     // the first eight, oldest first
  }
  CHECK(!heapFailPop(&r, &a));
  CHECK(heapFailPush(&r, 10, 5, 0x800, 0, 0, nullptr, "again", false));   // room again
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((const char*)a.task, "again");
  CHECK_EQ(r.overflow, 2u);
}

TEST(heaptrap_ring_indices_survive_wrap) {
  HeapFailRing r;
  heapFailRingInit(&r);
  r.head = r.tail = 0xFFFFFFFEu;
  for (uint32_t i = 0; i < 8; ++i) CHECK(heapFailPush(&r, i, i, 0, 0, 0, nullptr, "w", false));
  CHECK(!heapFailPush(&r, 9, 9, 0, 0, 0, nullptr, "w", false));
  HeapFailRec a;
  for (uint32_t i = 0; i < 8; ++i) {
    CHECK(heapFailPop(&r, &a));
    CHECK_EQ(a.size, i);
  }
  CHECK(!heapFailPop(&r, &a));
}

TEST(heaptrap_isr_record_reads_no_heap) {
  HeapFailRing r;
  heapFailRingInit(&r);
  CHECK(heapFailPush(&r, 5, 64, 0x1800, 1234, 999, nullptr, "ignored", true));
  HeapFailRec a;
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((int)a.isr, 1);
  CHECK_EQ((const char*)a.task, "isr");                         // never the interrupted task's name
  CHECK_EQ(a.freeInt, 0u);
  CHECK_EQ(a.largestInt, 0u);
}

TEST(heaptrap_task_name_is_bounded_and_printable) {
  char n[16];
  heapTrapCopyName(n, sizeof n, "averyveryverylongtaskname");
  CHECK_EQ((const char*)n, "averyveryverylo");                  // 15 bytes and the NUL
  CHECK_EQ(std::strlen(n), (size_t)15);
  heapTrapCopyName(n, sizeof n, nullptr);
  CHECK_EQ((const char*)n, "?");
  heapTrapCopyName(n, sizeof n, "a\tb\x7f" "c\xc3");
  CHECK_EQ((const char*)n, "a?b?c?");
  char one[1] = {'x'};
  heapTrapCopyName(one, sizeof one, "abc");
  CHECK_EQ(one[0], '\0');
  heapTrapCopyName(nullptr, 4, "abc");             // no destination: no write, no crash
  heapTrapCopyName(n, 0, "abc");
  // Through the ring: the hook's name copy is the same bounded one.
  HeapFailRing r;
  heapFailRingInit(&r);
  CHECK(heapFailPush(&r, 1, 1, 0, 0, 0, nullptr, "0123456789abcdefXYZ", false));
  HeapFailRec a;
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((const char*)a.task, "0123456789abcde");
}

// ------------------------------------------------------------ new minimum

TEST(heaptrap_new_min_logs_each_new_low_below_the_floor_once) {
  HeapMinLog m;
  heapMinLogInit(&m, 24576);
  CHECK(!heapMinLogStep(&m, 26344));               // above the floor: RC7's normal low
  CHECK(!heapMinLogStep(&m, 24576));               // the floor itself is not under it
  CHECK(heapMinLogStep(&m, 24575));
  CHECK(!heapMinLogStep(&m, 24575));               // the same value twice: one line
  CHECK(heapMinLogStep(&m, 744));
  CHECK(!heapMinLogStep(&m, 900));                 // the watermark never rises; ignore noise
  CHECK_EQ(m.lastLogged, 744u);
}

// -------------------------------------------------------------- the text

TEST(heaptrap_fail_line_names_size_caps_task_and_heap) {
  HeapFailRec r;
  std::memset(&r, 0, sizeof r);
  r.ms = 61234; r.size = 1048576; r.caps = 0x804; r.freeInt = 13824; r.largestInt = 7168;
  r.func = "heap_caps_malloc";
  heapTrapCopyName(r.task, sizeof r.task, "loopTask");
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in loopTask at 61234 ms, "
                       "free 13824 largest 7168 (heap_caps_malloc)\n"));
  r.func = nullptr;
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in loopTask at 61234 ms, "
                       "free 13824 largest 7168\n"));
  r.isr = 1;
  heapTrapCopyName(r.task, sizeof r.task, "isr");
  r.freeInt = r.largestInt = 0;
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in isr at 61234 ms, "
                       "free not read in an ISR\n"));
  char b[64];
  heapTrapFormatLost(b, sizeof b, 3);
  CHECK_EQ((const char*)b, "[heap] 3 alloc failure record(s) lost: ring full\n");
}

TEST(heaptrap_snapshot_lines) {
  HeapSnap s = snapFixture();
  CHECK_EQ(snapLine(s, 0),
           std::string("[heap] dip #1.1 at 71234 ms: free 15872 largest 9216 min 15104 "
                       "psram 6123456\n"));
  CHECK_EQ(snapLine(s, 1),
           std::string("[heap] dip #1.1 busy feeder route iss; tls route; yield 0; "
                       "tls_conn 592; sockets 5/16; loop web /metrics\n"));
  CHECK_EQ(snapLine(s, 2), std::string("[heap] dip #1.1 tasks 3, listed 3\n"));
  CHECK_EQ(snapLine(s, 3), std::string("[heap] dip #1.1 task loopTask X p1 c1 hwm 5120\n"));
  CHECK_EQ(snapLine(s, 4), std::string("[heap] dip #1.1 task route B p1 c0 hwm 4321 tls\n"));
  CHECK_EQ(snapLine(s, 5), std::string("[heap] dip #1.1 task tiT R p18 c- hwm 1800 psram-stack\n"));
  CHECK_EQ(snapLine(s, 6), std::string());         // past the last task
}

TEST(heaptrap_snapshot_context_variants) {
  HeapSnap s = snapFixture();
  s.busy = 0; s.tlsHolder = HT_TLS_FREE; s.tlsYield = 1; s.sockets = -1;
  s.loopStage = HT_STAGE_NONE;
  CHECK_EQ(snapLine(s, 1),
           std::string("[heap] dip #1.1 busy none; tls free; yield 1; tls_conn 592; "
                       "sockets n/a; loop loop\n"));
  s.busy = HT_BUSY_WX | HT_BUSY_LOGO | HT_BUSY_MAP;
  s.tlsHolder = HT_TLS_GONE; s.loopStage = 1; s.webRoute = HT_ROUTE_NONE; s.index = 2;
  CHECK_EQ(snapLine(s, 1),
           std::string("[heap] dip #1.2 busy wx logo map; tls (exited task); yield 1; "
                       "tls_conn 592; sockets n/a; loop web (request)\n"));
  s.tlsHolder = 9;                                 // an index past the listed tasks
  s.loopStage = 2;
  CHECK(has(snapLine(s, 1), "tls (exited task)"));
  CHECK(has(snapLine(s, 1), "loop feeder\n"));     // not the web stage: no path
  s.taskCount = 45; s.taskShown = 0;
  CHECK_EQ(snapLine(s, 2), std::string("[heap] dip #1.2 tasks 45, more than 40: not listed\n"));
  CHECK_EQ(snapLine(s, 3), std::string());
  s.taskShown = 200;                               // never past the array, whatever it says
  CHECK(!snapLine(s, 3 + AR_HEAPTRAP_MAX_TASKS - 1).empty());
  CHECK(snapLine(s, 3 + AR_HEAPTRAP_MAX_TASKS).empty());
  s.tasks[0].state = 9;                            // eInvalid and garbage alike
  CHECK(has(snapLine(s, 3), " ? p1"));
  s.tasks[0].state = 3;
  CHECK(has(snapLine(s, 3), " S p1"));
  s.tasks[0].state = 4;
  CHECK(has(snapLine(s, 3), " D p1"));
}

TEST(heaptrap_overlong_task_name_in_a_snapshot_is_cut) {
  HeapSnap s = snapFixture();
  std::memset(s.tasks[0].name, 'A', sizeof s.tasks[0].name);   // no NUL at all
  const std::string line = snapLine(s, 3);
  CHECK_EQ(line, std::string("[heap] dip #1.1 task AAAAAAAAAAAAAAA X p1 c1 hwm 5120\n"));
}

TEST(heaptrap_route_paths_are_fixed_literals) {
  CHECK_EQ(heapTrapRoutePath(WR_ROOT), "/");
  CHECK_EQ(heapTrapRoutePath(WR_SAVE), "/save");
  CHECK_EQ(heapTrapRoutePath(WR_WIFI), "/wifi");
  CHECK_EQ(heapTrapRoutePath(WR_NET), "/net");
  CHECK_EQ(heapTrapRoutePath(WR_FORGET), "/forget");
  CHECK_EQ(heapTrapRoutePath(WR_INTEGRATIONS), "/integrations");
  CHECK_EQ(heapTrapRoutePath(WR_UPDATE), "/update");
  CHECK_EQ(heapTrapRoutePath(WR_API_STATE), "/api/state");
  CHECK_EQ(heapTrapRoutePath(WR_API_CONFIG_GET), "/api/config");
  CHECK_EQ(heapTrapRoutePath(WR_API_CONFIG_POST), "/api/config");
  CHECK_EQ(heapTrapRoutePath(WR_API_SELECT), "/api/select");
  CHECK_EQ(heapTrapRoutePath(WR_API_PROBE), "/api/probe");
  CHECK_EQ(heapTrapRoutePath(WR_SCREEN), "/screen.bmp");
  CHECK_EQ(heapTrapRoutePath(WR_METRICS), "/metrics");
  CHECK_EQ(heapTrapRoutePath(WR_STALLS), "/api/stalls");
  // Not its path: tests/release/no-diag-endpoints.sh rejects any release ELF
  // holding the literal "/api/heapwalk", and this table is in every build.
  CHECK_EQ(heapTrapRoutePath(WR_HEAPWALK), "(diag heap walk)");
  CHECK_EQ(heapTrapRoutePath(WR_NOT_FOUND), "(not found)");
  CHECK_EQ(heapTrapRoutePath(HT_ROUTE_NONE), "(request)");
  CHECK_EQ(heapTrapRoutePath(99), "(unknown)");
  CHECK_EQ(heapTrapRoutePath(-7), "(unknown)");
  CHECK_EQ(heapTrapStageName(0), "lvgl");
  CHECK_EQ(heapTrapStageName(1), "web");
  CHECK_EQ(heapTrapStageName(9), "deadreck");
  CHECK_EQ(heapTrapStageName(10), "other");
  CHECK_EQ(heapTrapStageName(HT_STAGE_NONE), "loop");
}

TEST(heaptrap_formatter_never_emits_a_query_string) {
  char p[64];
  CHECK_EQ(heapTrapPathCopy(p, sizeof p, "/api/probe?url=http://feeder.example/x"), (size_t)10);
  CHECK_EQ((const char*)p, "/api/probe");
  heapTrapPathCopy(p, sizeof p, "/a#frag?x=1");
  CHECK_EQ((const char*)p, "/a");
  heapTrapPathCopy(p, sizeof p, "/a b&c=%20");
  CHECK_EQ((const char*)p, "/a_b_c__20");
  heapTrapPathCopy(p, 4, "/metrics");
  CHECK_EQ((const char*)p, "/me");
  heapTrapPathCopy(p, sizeof p, nullptr);
  CHECK_EQ((const char*)p, "");
  CHECK_EQ(heapTrapPathCopy(p, 0, "/x"), (size_t)0);
  // The watermark line takes a path from its caller: a query never survives.
  char b[256];
  heapTrapFormatNewMin(b, sizeof b, 23456, 140000, 45044, HT_BUSY_ROUTE, "route",
                       "/api/probe?url=http://user:pw@feeder.example/data&q=1");
  const std::string line = b;
  CHECK_EQ(line, std::string("[heap] new min 23456 (free 140000, largest 45044); busy route; "
                             "tls route; set in web /api/probe\n"));
  CHECK(!has(line, "?"));
  CHECK(!has(line, "url="));
  CHECK(!has(line, "@"));
  // Every route the snapshot can name, through the snapshot's own line.
  HeapSnap s = snapFixture();
  for (int r = -2; r <= WR_NOT_FOUND + 1; ++r) {
    s.webRoute = (int8_t)r;
    const std::string ctx = snapLine(s, 1);
    CHECK(!has(ctx, "?"));
    CHECK(!has(ctx, "="));
  }
}

TEST(heaptrap_new_min_without_web_and_other_lines) {
  char b[256];
  heapTrapFormatNewMin(b, sizeof b, 20000, 150000, 45044, 0, nullptr, nullptr);
  CHECK_EQ((const char*)b, "[heap] new min 20000 (free 150000, largest 45044); busy none; tls free\n");
  heapTrapFormatRecover(b, sizeof b, 1, 412, 205, 744, 744);
  CHECK_EQ((const char*)b, "[heap] dip #1 over after 412 ms, 205 samples: lowest 744, heap_min 744\n");
  heapTrapFormatArmed(b, sizeof b, true);
  CHECK_EQ((const char*)b, "[heap] trap armed: dip below 16384 B, re-arm at 20480, sampler 1 ms on core 1 "
              "prio 2, ring 8, tasks 40\n");
  heapTrapFormatArmed(b, sizeof b, false);
  CHECK(has(b, "trap armed"));
  CHECK(has(b, "\n[heap] trap: no PSRAM for the snapshot - dips are counted, not captured\n"));
}

TEST(heaptrap_text_is_truncated_safely) {
  char b[16];
  std::memset(b, 'z', sizeof b);
  HeapSnap s = snapFixture();
  const size_t n = heapTrapFormatSnapLine(b, sizeof b, &s, 0);
  CHECK_EQ(n, (size_t)15);
  CHECK_EQ(b[15], '\0');
  CHECK_EQ(std::string(b), std::string("[heap] dip #1.1"));
  HeapFailRec r;
  std::memset(&r, 0, sizeof r);
  heapTrapCopyName(r.task, sizeof r.task, "t");
  CHECK_EQ(heapTrapFormatFail(b, 1, &r), (size_t)0);
  CHECK_EQ(b[0], '\0');
  CHECK_EQ(heapTrapFormatFail(nullptr, 0, &r), (size_t)0);
  CHECK_EQ(heapTrapFormatSnapLine(b, sizeof b, nullptr, 0), (size_t)0);
}
