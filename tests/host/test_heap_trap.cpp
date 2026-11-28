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
  s.walked = 1;
  s.samplerLow = 14848; s.captureUs = 412; s.walkUs = 380; s.tlsAgeMs = 1840;
  s.allocBlocks = 912; s.freeBlocks = 37; s.allocBytes = 131072;
  s.infoRead = 1;
  s.hist.fineN = 3; s.hist.fine[0] = 30000; s.hist.fine[1] = 29000; s.hist.fine[2] = 15872;
  s.hist.coarseN = 2; s.hist.coarse[0] = 152000; s.hist.coarse[1] = 30000;
  s.hist.fineSpanMs = 23; s.hist.coarseSpanMs = 255;
  // The last start and end of each kind (review round 2, R2-M1).
  s.last.onMs[HEK_ISS] = 68000; s.last.offMs[HEK_ISS] = 68300;
  s.last.onMs[HEK_ROUTE] = 69394;
  s.last.onMs[HEK_TLS] = 69400;
  s.last.onMs[HEK_WEB] = 71230;
  s.last.onSeen = (1u << HEK_ISS) | (1u << HEK_ROUTE) | (1u << HEK_TLS) | (1u << HEK_WEB);
  s.last.offSeen = (1u << HEK_ISS);
  s.evN = 3;
  s.ev[0].ms = 69394; s.ev[0].kind = HEK_ROUTE; s.ev[0].on = 1;
  s.ev[1].ms = 69400; s.ev[1].kind = HEK_TLS; s.ev[1].on = 1;
  heapTrapCopyName(s.ev[1].who, sizeof s.ev[1].who, "route");
  s.ev[2].ms = 71230; s.ev[2].kind = HEK_WEB; s.ev[2].on = 1; s.ev[2].arg = WR_METRICS;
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
  CHECK(heapFailPush(&r, 61234, 1048576, 0x804, 13824, HFH_READ, "heap_caps_malloc", "loopTask", nullptr, 0));
  CHECK(heapFailPush(&r, 61300, 1600, 0x1800, 13000, HFH_READ, nullptr, "wifi", nullptr, 0));
  CHECK_EQ(r.total, 2u);                           // airradar_alloc_failed_total
  CHECK_EQ(r.lastSize, 1600u);                     // airradar_alloc_failed_last_size
  CHECK_EQ(r.overflow, 0u);
  HeapFailRec a;
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ(a.ms, 61234u);
  CHECK_EQ(a.size, 1048576u);
  CHECK_EQ(a.caps, 0x804u);
  CHECK_EQ(a.freeInt, 13824u);
  CHECK_EQ(a.func, "heap_caps_malloc");
  CHECK_EQ((const char*)a.task, "loopTask");
  CHECK_EQ((int)a.how, (int)HFH_READ);
  CHECK_EQ(a.pcs[0], 0u);                          // no backtrace given: none recorded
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
    CHECK(heapFailPush(&r, i, 100 + i, 0x800, 0, HFH_READ, nullptr, "t", nullptr, 0));
  CHECK(!heapFailPush(&r, 8, 999, 0x800, 0, HFH_READ, nullptr, "late", nullptr, 0));
  CHECK(!heapFailPush(&r, 9, 998, 0x800, 0, HFH_READ, nullptr, "later", nullptr, 0));
  CHECK_EQ(r.overflow, 2u);                        // airradar_heaptrap_overflow_total's ring half
  CHECK_EQ(r.total, 10u);                          // a dropped failure is still a failure
  CHECK_EQ(r.lastSize, 998u);
  HeapFailRec a;
  for (uint32_t i = 0; i < 8; ++i) {
    CHECK(heapFailPop(&r, &a));
    CHECK_EQ(a.size, 100 + i);                     // the first eight, oldest first
  }
  CHECK(!heapFailPop(&r, &a));
  CHECK(heapFailPush(&r, 10, 5, 0x800, 0, HFH_READ, nullptr, "again", nullptr, 0));   // room again
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((const char*)a.task, "again");
  CHECK_EQ(r.overflow, 2u);
}

TEST(heaptrap_ring_indices_survive_wrap) {
  HeapFailRing r;
  heapFailRingInit(&r);
  r.head = r.tail = 0xFFFFFFFEu;
  for (uint32_t i = 0; i < 8; ++i) CHECK(heapFailPush(&r, i, i, 0, 0, HFH_READ, nullptr, "w", nullptr, 0));
  CHECK(!heapFailPush(&r, 9, 9, 0, 0, HFH_READ, nullptr, "w", nullptr, 0));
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
  CHECK(heapFailPush(&r, 5, 64, 0x1800, 1234, HFH_ISR, nullptr, "ignored", nullptr, 0));
  HeapFailRec a;
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((int)a.how, (int)HFH_ISR);
  CHECK_EQ((const char*)a.task, "isr");                         // never the interrupted task's name
  CHECK_EQ(a.freeInt, 0u);
}

TEST(heaptrap_record_without_a_read_carries_no_value) {
  // sec-L2: a task with the cache off, or a burst that found the ring full,
  // reads nothing -- and a free value passed anyway must not be kept.
  HeapFailRing r;
  heapFailRingInit(&r);
  const uint32_t pcs[6] = {0xC2001234u, 0x80376020u, 0x420a0000u, 0, 0x42000010u, 0x42999999u};
  CHECK(heapFailPush(&r, 7, 32, 0x800, 4444, HFH_CACHE_OFF, nullptr, "spi", pcs, 6));
  CHECK(heapFailPush(&r, 8, 33, 0x800, 5555, HFH_BUSY, nullptr, "wifi", pcs, 2));
  CHECK(heapFailPush(&r, 9, 34, 0x800, 6666, 9, nullptr, "odd", nullptr, 3));   // unknown how
  HeapFailRec a;
  CHECK(heapFailPeek(&r, &a));
  CHECK_EQ((int)a.how, (int)HFH_CACHE_OFF);
  CHECK_EQ(a.freeInt, 0u);
  CHECK_EQ((const char*)a.task, "spi");
  CHECK_EQ(a.pcs[0], 0xC2001234u);                 // raw: fixed up only for printing
  CHECK_EQ(a.pcs[3], 0u);
  CHECK_EQ(a.pcs[4], 0x42000010u);                 // AR_HEAPTRAP_PCS (5) kept, the sixth not
  heapFailDrop(&r);
  CHECK(heapFailPeek(&r, &a));
  CHECK_EQ((int)a.how, (int)HFH_BUSY);
  CHECK_EQ(a.freeInt, 0u);
  CHECK_EQ(a.pcs[1], 0x80376020u);
  CHECK_EQ(a.pcs[2], 0u);                          // only npcs copied, the rest cleared
  heapFailDrop(&r);
  CHECK(heapFailPeek(&r, &a));
  CHECK_EQ((int)a.how, (int)HFH_CACHE_OFF);        // an unknown "how" is treated as not read
  CHECK_EQ(a.freeInt, 0u);
  CHECK_EQ(a.pcs[0], 0u);                          // null pcs: none
  heapFailDrop(&r);
  CHECK(!heapFailPeek(&r, &a));
  heapFailDrop(&r);                                // dropping an empty ring is a no-op
  CHECK_EQ(r.tail, r.head);
}

TEST(heaptrap_shallow_record_keeps_its_free_and_no_callers) {
  HeapFailRing r;
  heapFailRingInit(&r);
  const uint32_t pcs[2] = {0x42001234u, 0x42005678u};
  CHECK(heapFailPush(&r, 7, 32, 0x800, 4444, HFH_READ_SHALLOW, nullptr, "ipc0", pcs, 2));
  HeapFailRec a;
  CHECK(heapFailPeek(&r, &a));
  CHECK_EQ((int)a.how, (int)HFH_READ_SHALLOW);
  CHECK_EQ(a.freeInt, 4444u);
  CHECK_EQ(a.pcs[0], 0u);                          // shallow: no unwind, whatever was passed
}

// Review rounds 2 and 3 (sec R2-L4, R3-L1): the hook runs on the FAILING
// task's stack. With less than the unwind margin left it reads free but no
// callers; with less than the read margin it reads nothing at all, because
// heap_caps_get_free_size is a call with frames of its own. Both inputs are
// IRAM-safe reads (the stack pointer and the TCB's stack start).
TEST(heaptrap_hook_reads_only_what_the_stack_can_afford) {
  const uint32_t base = 0x3FC90000u;
  CHECK_EQ((int)heapTrapHowForStack(base + 1024, base, 256, 512), (int)HFH_READ);
  CHECK_EQ((int)heapTrapHowForStack(base + 512, base, 256, 512), (int)HFH_READ);   // exactly
  CHECK_EQ((int)heapTrapHowForStack(base + 511, base, 256, 512), (int)HFH_READ_SHALLOW);
  CHECK_EQ((int)heapTrapHowForStack(base + 256, base, 256, 512), (int)HFH_READ_SHALLOW);
  CHECK_EQ((int)heapTrapHowForStack(base + 255, base, 256, 512), (int)HFH_STACK_LOW);
  CHECK_EQ((int)heapTrapHowForStack(base - 16, base, 256, 512), (int)HFH_STACK_LOW);  // corrupt
  CHECK_EQ((int)heapTrapHowForStack(base + 4096, 0, 256, 512), (int)HFH_STACK_LOW);   // unknown
}

TEST(heaptrap_stack_low_record_reads_nothing) {
  HeapFailRing r;
  heapFailRingInit(&r);
  const uint32_t pcs[1] = {0x42001234u};
  CHECK(heapFailPush(&r, 7, 32, 0x800, 4444, HFH_STACK_LOW, nullptr, "ipc0", pcs, 1));
  HeapFailRec a;
  CHECK(heapFailPeek(&r, &a));
  CHECK_EQ((int)a.how, (int)HFH_STACK_LOW);
  CHECK_EQ(a.freeInt, 0u);
  CHECK_EQ(a.pcs[0], 0u);
  char b[160];
  heapTrapFormatFail(b, sizeof b, &a);
  CHECK_EQ((const char*)b, "[heap] alloc failed: 32 B caps 0x800 in ipc0 at 7 ms, "
                           "free not read: stack low\n");
}

// Review round 4, code R4-L2: the baseline is the first IDLE moment after
// AR_HEAPTRAP_BASELINE_AT_MS -- no network task, no TLS holder -- so it is
// not a TLS handshake's low; past the give-up time it is taken anyway.
TEST(heaptrap_baseline_waits_for_an_idle_moment) {
  const uint32_t at = 600000, giveUp = 300000;
  CHECK_EQ((int)heapBaselineDue(599999, at, giveUp, 0, false), (int)HBD_NOT_YET);
  CHECK_EQ((int)heapBaselineDue(600000, at, giveUp, 0, false), (int)HBD_IDLE);
  CHECK_EQ((int)heapBaselineDue(600000, at, giveUp, HT_BUSY_FEEDER, false), (int)HBD_NOT_YET);
  CHECK_EQ((int)heapBaselineDue(700000, at, giveUp, 0, true), (int)HBD_NOT_YET);   // TLS held
  CHECK_EQ((int)heapBaselineDue(899999, at, giveUp, HT_BUSY_MAP, true), (int)HBD_NOT_YET);
  CHECK_EQ((int)heapBaselineDue(900000, at, giveUp, HT_BUSY_MAP, true), (int)HBD_GAVE_UP);
  CHECK_EQ((int)heapBaselineDue(900000, at, giveUp, 0, false), (int)HBD_IDLE);      // idle wins
}

TEST(heaptrap_ring_full_precheck_matches_the_push) {
  HeapFailRing r;
  heapFailRingInit(&r);
  for (uint32_t i = 0; i < 7; ++i) {
    CHECK(!heapFailRingFull(&r));
    CHECK(heapFailPush(&r, i, i, 0, 0, HFH_READ, nullptr, "t", nullptr, 0));
  }
  CHECK(!heapFailRingFull(&r));
  CHECK(heapFailPush(&r, 7, 7, 0, 0, HFH_READ, nullptr, "t", nullptr, 0));
  CHECK(heapFailRingFull(&r));                     // eight waiting: the next push only counts
  heapFailDrop(&r);
  CHECK(!heapFailRingFull(&r));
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
  CHECK(heapFailPush(&r, 1, 1, 0, 0, HFH_READ, nullptr, "0123456789abcdefXYZ", nullptr, 0));
  HeapFailRec a;
  CHECK(heapFailPop(&r, &a));
  CHECK_EQ((const char*)a.task, "0123456789abcde");
}

// ------------------------------------------------------------ new minimum

TEST(heaptrap_new_min_logs_each_new_low_below_the_floor_once) {
  HeapMinLog m;
  heapMinLogInit(&m, 24576);   // the floor is a parameter; 24 K here is arbitrary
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
  r.ms = 61234; r.size = 1048576; r.caps = 0x804; r.freeInt = 13824; r.how = HFH_READ;
  r.func = "heap_caps_malloc";
  heapTrapCopyName(r.task, sizeof r.task, "loopTask");
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in loopTask at 61234 ms, "
                       "free 13824 (heap_caps_malloc)\n"));
  r.func = nullptr;
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in loopTask at 61234 ms, "
                       "free 13824\n"));
  // The callers, as addr2line wants them: window bits cleared, minus the call.
  r.pcs[0] = 0xC2001234u; r.pcs[1] = 0x80376020u; r.pcs[2] = 0; r.pcs[3] = 0x42abcdefu;
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in loopTask at 61234 ms, "
                       "free 13824 from 0x42001231 0x4037601d 0x42abcdec\n"));
  std::memset(r.pcs, 0, sizeof r.pcs);
  r.how = HFH_ISR;
  heapTrapCopyName(r.task, sizeof r.task, "isr");
  r.freeInt = 0;
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in isr at 61234 ms, "
                       "free not read in an ISR\n"));
  r.how = HFH_CACHE_OFF;
  CHECK(has(fmtFail(r), ", free not read with the cache off\n"));
  r.how = HFH_BUSY;
  CHECK(has(fmtFail(r), ", free not read (ring full)\n"));
  // Review round 2, sec R2-L4: free read, but too little stack to unwind.
  r.how = HFH_READ_SHALLOW;
  r.freeInt = 13824;
  r.func = "heap_caps_malloc";
  CHECK_EQ(fmtFail(r),
           std::string("[heap] alloc failed: 1048576 B caps 0x804 in isr at 61234 ms, "
                       "free 13824 (heap_caps_malloc); callers not read: stack low\n"));
  r.func = nullptr;
  char b[64];
  heapTrapFormatLost(b, sizeof b, 3);
  CHECK_EQ((const char*)b, "[heap] 3 alloc failure record(s) lost: ring full\n");
}

TEST(heaptrap_snapshot_lines) {
  HeapSnap s = snapFixture();
  CHECK_EQ(snapLine(s, 0),
           std::string("[heap] dip #1.1 at 71234 ms: free 15872 largest 9216 min 15104 "
                       "psram 6123456; sampler low 14848; capture 412 us, walk 380 us\n"));
  CHECK_EQ(snapLine(s, 1),
           std::string("[heap] dip #1.1 blocks 912 used (131072 B), 37 free\n"));
  CHECK_EQ(snapLine(s, 2),
           std::string("[heap] dip #1.1 busy feeder route iss; tls route held 1840 ms; yield 0; "
                       "tls_conn 592; sockets 5/16; loop web /metrics\n"));
  CHECK_EQ(snapLine(s, 3),
           std::string("[heap] dip #1.1 free by 8 samples over 23 ms, oldest first: "
                       "30000 29000 15872\n"));
  CHECK_EQ(snapLine(s, 4),
           std::string("[heap] dip #1.1 free by 128 samples over 255 ms, oldest first: "
                       "152000 30000\n"));
  CHECK_EQ(snapLine(s, 5),
           std::string("[heap] dip #1.1 last start/end, ms before: feeder -/- route 1840/- "
                       "wx -/- iss 3234/2934 logo -/- map -/- tls 1834/- web 4/-\n"));
  CHECK_EQ(snapLine(s, 6), std::string("[heap] dip #1.1 event -1840 ms route start\n"));
  CHECK_EQ(snapLine(s, 7), std::string("[heap] dip #1.1 event -1834 ms tls grant route\n"));
  CHECK_EQ(snapLine(s, 8), std::string("[heap] dip #1.1 event -4 ms web /metrics\n"));
  CHECK_EQ(snapLine(s, 9), std::string("[heap] dip #1.1 tasks 3, listed 3\n"));
  CHECK_EQ(snapLine(s, 10), std::string("[heap] dip #1.1 task loopTask X p1 c1 hwm 5120\n"));
  CHECK_EQ(snapLine(s, 11), std::string("[heap] dip #1.1 task route B p1 c0 hwm 4321 tls\n"));
  CHECK_EQ(snapLine(s, 12), std::string("[heap] dip #1.1 task tiT R p18 c- hwm 1800 psram-stack\n"));
  CHECK_EQ(snapLine(s, 13), std::string());        // past the last task
  // A table entry later than the capture (the sampler wrote it in the same
  // tick) reads as +N, never as a wrapped number.
  s.last.offMs[HEK_ISS] = 71236;
  CHECK(has(snapLine(s, 5), " iss 3234/+2 "));
  // Review round 2, sec R2-L3: a deeper capture takes no heap_caps_get_info
  // walk, and says so rather than printing zeros.
  s.infoRead = 0; s.index = 2;
  CHECK_EQ(snapLine(s, 0),
           std::string("[heap] dip #1.2 at 71234 ms: free 15872 largest n/a min 15104 "
                       "psram 6123456; sampler low 14848; capture 412 us, walk 380 us\n"));
  CHECK_EQ(snapLine(s, 1), std::string("[heap] dip #1.2 blocks not read: a deeper capture\n"));
}

TEST(heaptrap_snapshot_history_events_and_kinds) {
  HeapSnap s = snapFixture();
  s.hist.fineN = 0; s.hist.coarseN = 0;
  CHECK_EQ(snapLine(s, 3), std::string("[heap] dip #1.1 free by 8 samples, oldest first: none\n"));
  CHECK_EQ(snapLine(s, 4), std::string("[heap] dip #1.1 free by 128 samples, oldest first: none\n"));
  s.hist.fineN = 200; s.hist.coarseN = 200;        // never past the arrays
  CHECK(has(snapLine(s, 3), "oldest first: 30000 29000 15872 0 0"));
  // Every event kind and both directions.
  s.evN = 6;
  s.ev[0].kind = HEK_FEEDER; s.ev[0].on = 0;
  s.ev[1].kind = HEK_TLS; s.ev[1].on = 0;
  s.ev[2].kind = HEK_WEB; s.ev[2].on = 0;
  s.ev[3].ms = 71234; s.ev[3].kind = HEK_MAP; s.ev[3].on = 1;
  s.ev[4].ms = 71240; s.ev[4].kind = 42; s.ev[4].on = 1;       // later than the capture; unknown
  s.ev[5].ms = 71000; s.ev[5].kind = HEK_TLS; s.ev[5].on = 1;  // no name recorded
  CHECK_EQ(snapLine(s, 6), std::string("[heap] dip #1.1 event -1840 ms feeder end\n"));
  CHECK_EQ(snapLine(s, 7), std::string("[heap] dip #1.1 event -1834 ms tls release route\n"));
  CHECK_EQ(snapLine(s, 8), std::string("[heap] dip #1.1 event -4 ms web /metrics done\n"));
  CHECK_EQ(snapLine(s, 9), std::string("[heap] dip #1.1 event -0 ms map start\n"));
  CHECK_EQ(snapLine(s, 10), std::string("[heap] dip #1.1 event +6 ms ? start\n"));
  CHECK_EQ(snapLine(s, 11), std::string("[heap] dip #1.1 event -234 ms tls grant ?\n"));
  CHECK_EQ(snapLine(s, 12), std::string("[heap] dip #1.1 tasks 3, listed 3\n"));
  s.evN = 250;                                     // clamped to AR_HEAPTRAP_SNAP_EVENTS
  CHECK(has(snapLine(s, 6 + AR_HEAPTRAP_SNAP_EVENTS), "tasks 3, listed 3"));
  // A deeper capture does not walk the tasks: the events say what changed.
  s.evN = 0; s.walked = 0; s.index = 2;
  CHECK_EQ(snapLine(s, 6),
           std::string("[heap] dip #1.2 tasks not walked: a deeper capture, see its events\n"));
  CHECK_EQ(snapLine(s, 7), std::string());
  // A capture asked for by a new allocator minimum.
  s = snapFixture();
  s.kind = HSK_MIN; s.episode = 4; s.tlsHolder = HT_TLS_FREE;
  CHECK_EQ(snapLine(s, 1), std::string("[heap] min #4 blocks 912 used (131072 B), 37 free\n"));
  CHECK(has(snapLine(s, 2), "; tls free; yield"));             // no age without a holder
  s.tlsHolder = HT_TLS_GONE;
  CHECK(has(snapLine(s, 2), "; tls (exited task) held 1840 ms; "));
  // The holder's name as copied at the grant: a deeper capture has no task
  // list to look it up in, and a walked one may not list it any more.
  heapTrapCopyName(s.tlsName, sizeof s.tlsName, "route");
  s.walked = 0;
  CHECK(has(snapLine(s, 2), "; tls route held 1840 ms; "));
  s.walked = 1;
  CHECK(has(snapLine(s, 2), "; tls route (not in the task list) held 1840 ms; "));
  s.tlsHolder = 1;                                 // listed: the task line is marked too
  CHECK(has(snapLine(s, 2), "; tls route held 1840 ms; "));
  CHECK(has(snapLine(s, 11), "hwm 4321 tls\n"));
}

TEST(heaptrap_snapshot_context_variants) {
  HeapSnap s = snapFixture();
  s.busy = 0; s.tlsHolder = HT_TLS_FREE; s.tlsYield = 1; s.sockets = -1;
  s.loopStage = HT_STAGE_NONE;
  CHECK_EQ(snapLine(s, 2),
           std::string("[heap] dip #1.1 busy none; tls free; yield 1; tls_conn 592; "
                       "sockets n/a; loop loop\n"));
  s.busy = HT_BUSY_WX | HT_BUSY_LOGO | HT_BUSY_MAP;
  s.tlsHolder = HT_TLS_GONE; s.loopStage = 1; s.webRoute = HT_ROUTE_NONE; s.index = 2;
  CHECK_EQ(snapLine(s, 2),
           std::string("[heap] dip #1.2 busy wx logo map; tls (exited task) held 1840 ms; yield 1; "
                       "tls_conn 592; sockets n/a; loop web (request)\n"));
  s.tlsHolder = 9;                                 // an index past the listed tasks
  s.loopStage = 2;
  CHECK(has(snapLine(s, 2), "tls (exited task)"));
  CHECK(has(snapLine(s, 2), "loop feeder\n"));     // not the web stage: no path
  s.taskCount = 45; s.taskShown = 0;
  CHECK_EQ(snapLine(s, 9), std::string("[heap] dip #1.2 tasks 45, more than 40: not listed\n"));
  CHECK_EQ(snapLine(s, 10), std::string());
  s.taskShown = 200;                               // never past the array, whatever it says
  CHECK(!snapLine(s, 10 + AR_HEAPTRAP_MAX_TASKS - 1).empty());
  CHECK(snapLine(s, 10 + AR_HEAPTRAP_MAX_TASKS).empty());
  s.tasks[0].state = 9;                            // eInvalid and garbage alike
  CHECK(has(snapLine(s, 10), " ? p1"));
  s.tasks[0].state = 3;
  CHECK(has(snapLine(s, 10), " S p1"));
  s.tasks[0].state = 4;
  CHECK(has(snapLine(s, 10), " D p1"));
}

TEST(heaptrap_overlong_task_name_in_a_snapshot_is_cut) {
  HeapSnap s = snapFixture();
  std::memset(s.tasks[0].name, 'A', sizeof s.tasks[0].name);   // no NUL at all
  const std::string line = snapLine(s, 10);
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
  HeapMinLine m{};
  m.minNow = 19456; m.freeNow = 140000; m.largestNow = 45044; m.largestRead = true;
  m.busy = HT_BUSY_ROUTE;
  m.tlsHolder = "route"; m.tlsAgeMs = 900; m.samplerLow = 20100;
  m.webPath = "/api/probe?url=http://user:pw@feeder.example/data&q=1";
  heapTrapFormatNewMin(b, sizeof b, &m);
  const std::string line = b;
  CHECK_EQ(line, std::string("[heap] new min 19456 (free 140000, largest 45044); busy route; "
                             "tls route held 900 ms; sampler low 20100; set in web /api/probe\n"));
  CHECK(!has(line, "?"));
  CHECK(!has(line, "url="));
  CHECK(!has(line, "@"));
  // Every route the snapshot can name, through the snapshot's own line.
  HeapSnap s = snapFixture();
  for (int r = -2; r <= WR_NOT_FOUND + 1; ++r) {
    s.webRoute = (int8_t)r;
    const std::string ctx = snapLine(s, 2);
    CHECK(!has(ctx, "?"));
    CHECK(!has(ctx, "="));
  }
}

TEST(heaptrap_new_min_without_web_and_other_lines) {
  char b[256];
  HeapMinLine m{};
  m.minNow = 15000; m.freeNow = 150000; m.largestNow = 45044; m.largestRead = true;
  m.samplerLow = 21000;
  heapTrapFormatNewMin(b, sizeof b, &m);
  CHECK_EQ((const char*)b, "[heap] new min 15000 (free 150000, largest 45044); busy none; tls free; "
                           "sampler low 21000\n");
  m.unseen = true; m.captured = true; m.serial = 3;
  heapTrapFormatNewMin(b, sizeof b, &m);
  CHECK_EQ((const char*)b, "[heap] new min 15000 (free 150000, largest 45044); busy none; tls free; "
                           "sampler low 21000; shorter than the sampler's period; "
                           "capture min #3 follows\n");
  // Review round 3, code R3-L4: a merged line's largest block is from an
  // earlier moment than its minimum, so it is not printed as if it were not.
  m.largestRead = false;
  heapTrapFormatNewMin(b, sizeof b, &m);
  CHECK(has(b, "[heap] new min 15000 (free 150000, largest n/a); "));
  CHECK_EQ(heapTrapFormatNewMin(b, sizeof b, nullptr), (size_t)0);
  // Review round 3, code R3-L3: HIL 32 (b) compares a dip's block counts
  // with a steady-state baseline, which the console now prints once.
  // Review round 4, code R4-L2: it says what was running, idle or not.
  HeapBaseline bl{};
  bl.ms = 600012; bl.freeInt = 148000; bl.largest = 45044;
  bl.allocBlocks = 1012; bl.allocBytes = 151234; bl.freeBlocks = 41;
  heapTrapFormatBaseline(b, sizeof b, &bl);
  CHECK_EQ((const char*)b, "[heap] baseline at 600012 ms: free 148000 largest 45044; "
                           "blocks 1012 used (151234 B), 41 free; busy none; tls free\n");
  bl.busy = HT_BUSY_ROUTE | HT_BUSY_MAP; bl.tlsHolder = "route"; bl.tlsAgeMs = 850;
  bl.notIdle = true; bl.ms = 900000;
  heapTrapFormatBaseline(b, sizeof b, &bl);
  CHECK_EQ((const char*)b, "[heap] baseline at 900000 ms: free 148000 largest 45044; "
                           "blocks 1012 used (151234 B), 41 free; busy route map; "
                           "tls route held 850 ms; not idle by the give-up time\n");
  CHECK_EQ(heapTrapFormatBaseline(b, sizeof b, nullptr), (size_t)0);
  HeapTlsWatch w;
  heapTlsWatchInit(&w, 20480);
  w.sessions = 12; w.endLow = 19000; w.endDurMs = 512;
  heapTrapCopyName(w.endName, sizeof w.endName, "route");
  heapTrapFormatTlsSession(b, sizeof b, &w);
  CHECK_EQ((const char*)b, "[heap] tls session #12 route: lowest free 19000 in 512 ms\n");
  CHECK_EQ(heapTrapFormatTlsSession(b, sizeof b, nullptr), (size_t)0);
  // Review round 2, code R2-L2: the end record carries the history, so the
  // bottom and the rise are on the console, not just the lowest value.
  HeapEndRec e{1, 412, 205, 744, 0};
  HeapHistView hv{};
  hv.fineN = 2; hv.fine[0] = 900; hv.fine[1] = 744; hv.fineSpanMs = 15;
  hv.coarseN = 1; hv.coarse[0] = 744; hv.coarseSpanMs = 127;
  CHECK(heapTrapFormatEndLine(b, sizeof b, &e, &hv, 744, 0) > 0);
  CHECK_EQ((const char*)b, "[heap] dip #1 over after 412 ms, 205 samples: lowest 744, heap_min 744\n");
  heapTrapFormatEndLine(b, sizeof b, &e, &hv, 744, 1);
  CHECK_EQ((const char*)b, "[heap] dip #1 over free by 8 samples over 15 ms, oldest first: 900 744\n");
  heapTrapFormatEndLine(b, sizeof b, &e, &hv, 744, 2);
  CHECK_EQ((const char*)b, "[heap] dip #1 over free by 128 samples over 127 ms, oldest first: 744\n");
  CHECK_EQ(heapTrapFormatEndLine(b, sizeof b, &e, &hv, 744, 3), (size_t)0);
  CHECK(heapTrapFormatEndLine(b, sizeof b, &e, nullptr, 744, 0) > 0);   // no PSRAM: no history
  CHECK_EQ(heapTrapFormatEndLine(b, sizeof b, &e, nullptr, 744, 1), (size_t)0);
  CHECK_EQ(heapTrapFormatEndLine(b, sizeof b, nullptr, &hv, 744, 0), (size_t)0);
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

// Review round 1 of the hand-over rings, M-2: how many deeper captures an
// episode's fall earned and did not get, and the end line that says so.
TEST(heaptrap_deeper_captures_an_episode_missed) {
  HeapDip d;
  heapDipInit(&d, 16384, 4096, 4096, 3);
  CHECK_EQ(heapDipDeeperMissed(nullptr), 0u);
  CHECK_EQ(heapDipDeeperMissed(&d), 0u);             // no episode yet
  heapDipStep(&d, 15000, 1);                         // the edge, taken at 15,000
  heapDipSnapTaken(&d, 15000);
  heapDipStep(&d, 10905, 2);                         // under 4 K below it: none earned
  CHECK_EQ(heapDipDeeperMissed(&d), 0u);
  heapDipStep(&d, 10904, 3);                         // exactly 4 K: one earned, not taken
  CHECK_EQ(heapDipDeeperMissed(&d), 1u);
  heapDipStep(&d, 1000, 4);                          // three levels, but only two remain
  CHECK_EQ(heapDipDeeperMissed(&d), 2u);
  heapDipSnapTaken(&d, 1000);                        // a deeper one was taken at the bottom
  CHECK_EQ(heapDipDeeperMissed(&d), 0u);
  heapDipSnapTaken(&d, 1000);
  CHECK_EQ(heapDipDeeperMissed(&d), 0u);             // the budget is spent
  // An episode with no capture at all is an overflow, not a missed deeper one.
  HeapDip e;
  heapDipInit(&e, 16384, 4096, 4096, 3);
  heapDipStep(&e, 15000, 1);
  heapDipStep(&e, 1000, 2);
  CHECK_EQ(heapDipDeeperMissed(&e), 0u);

  char b[256];
  HeapEndRec r{3, 20, 21, 1000, 2};
  heapTrapFormatEndLine(b, sizeof b, &r, nullptr, 900, 0);
  CHECK_EQ((const char*)b, "[heap] dip #3 over after 20 ms, 21 samples: lowest 1000, heap_min 900; "
                           "2 deeper captures skipped\n");
  r.deeperMissed = 1;
  heapTrapFormatEndLine(b, sizeof b, &r, nullptr, 900, 0);
  CHECK_EQ((const char*)b, "[heap] dip #3 over after 20 ms, 21 samples: lowest 1000, heap_min 900; "
                           "1 deeper capture skipped\n");
}
