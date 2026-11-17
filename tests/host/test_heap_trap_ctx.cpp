// Host tests for logic/heap_trap_ctx (rule 44, review round 1): the print
// gate (H1), the episode-event plan (M5), the sampler's history, event log
// and per-TLS-session low (H2), and the new-minimum capture and unseen-dip
// decisions (M1, H2.6). Expected values are written out (rule 27).
#include "minitest.h"
#include "logic/heap_trap.h"
#include "logic/heap_trap_ctx.h"
#include "logic/web_policy.h"
#include <cstring>
#include <string>

namespace {
HeapPrintGate gateFresh() {
  HeapPrintGate g;
  heapPrintGateInit(&g, 2, 40, 2000);   // the shipped constants, spelled out
  return g;
}
const int kA = 1, kB = 2;               // two distinct "task handles"
}  // namespace

// ------------------------------------------------------------ print gate

TEST(heapprint_pass_budget_two_lines) {
  HeapPrintGate g = gateFresh();
  heapPrintPassBegin(&g, 1000);
  CHECK_EQ((int)heapPrintAsk(&g, 1000, 80, 4096), (int)HPV_WRITE);
  CHECK_EQ((int)heapPrintAsk(&g, 1000, 80, 4096), (int)HPV_WRITE);
  CHECK_EQ((int)heapPrintAsk(&g, 1000, 80, 4096), (int)HPV_WAIT);    // the third waits
  heapPrintPassBegin(&g, 1002);
  CHECK_EQ((int)heapPrintAsk(&g, 1002, 80, 4096), (int)HPV_WRITE);   // next pass
  CHECK_EQ(g.dropped, 0u);
}

TEST(heapprint_per_second_cap) {
  HeapPrintGate g = gateFresh();
  uint32_t now = 5000;
  int written = 0;
  for (int pass = 0; pass < 30; ++pass, now += 10) {                 // 300 ms of passes
    heapPrintPassBegin(&g, now);
    for (int k = 0; k < 100 && heapPrintAsk(&g, now, 60, -1) == HPV_WRITE; ++k) ++written;
  }
  CHECK_EQ(written, 40);                                             // 40 a second, not 60
  heapPrintPassBegin(&g, 5999);
  CHECK_EQ((int)heapPrintAsk(&g, 5999, 60, -1), (int)HPV_WAIT);      // same window
  heapPrintPassBegin(&g, 6000);
  CHECK_EQ((int)heapPrintAsk(&g, 6000, 60, -1), (int)HPV_WRITE);     // a new second
}

TEST(heapprint_never_writes_what_the_console_cannot_take) {
  HeapPrintGate g = gateFresh();
  heapPrintPassBegin(&g, 100);
  CHECK_EQ((int)heapPrintAsk(&g, 100, 81, 80), (int)HPV_WAIT);       // one byte short
  CHECK_EQ((int)heapPrintAsk(&g, 100, 80, 80), (int)HPV_WRITE);      // exactly fits
  CHECK_EQ((int)heapPrintAsk(&g, 100, 5000, -1), (int)HPV_WRITE);    // no host: cannot block
}

TEST(heapprint_drops_a_line_refused_for_stale_ms_and_counts_it) {
  HeapPrintGate g = gateFresh();
  heapPrintPassBegin(&g, 10000);
  CHECK_EQ((int)heapPrintAsk(&g, 10000, 100, 0), (int)HPV_WAIT);     // refused: clock starts
  heapPrintPassBegin(&g, 11999);
  CHECK_EQ((int)heapPrintAsk(&g, 11999, 100, 10), (int)HPV_WAIT);
  heapPrintPassBegin(&g, 12000);
  CHECK_EQ((int)heapPrintAsk(&g, 12000, 100, 10), (int)HPV_DROP);    // 2000 ms: give up
  CHECK_EQ(g.dropped, 1u);
  CHECK_EQ((int)heapPrintAsk(&g, 12000, 100, 10), (int)HPV_WAIT);    // the next line starts over
  heapPrintPassBegin(&g, 12500);
  CHECK_EQ((int)heapPrintAsk(&g, 12500, 100, 200), (int)HPV_WRITE);  // room again
  heapPrintPassBegin(&g, 14600);
  CHECK_EQ((int)heapPrintAsk(&g, 14600, 100, 0), (int)HPV_WAIT);     // a write reset the clock
  CHECK_EQ(g.dropped, 1u);
}

TEST(heapprint_budget_waits_never_age_into_a_drop) {
  HeapPrintGate g;
  heapPrintGateInit(&g, 1, 1, 2000);
  heapPrintPassBegin(&g, 0);
  CHECK_EQ((int)heapPrintAsk(&g, 0, 10, -1), (int)HPV_WRITE);
  for (uint32_t t = 1; t < 999; t += 100) {
    heapPrintPassBegin(&g, t);
    CHECK_EQ((int)heapPrintAsk(&g, t, 10, 0), (int)HPV_WAIT);        // budget, not the console
  }
  // The console has had no room all along, but the line was only ever held
  // by the budget: its refusal clock starts now, so it waits, not drops.
  heapPrintPassBegin(&g, 3000);
  CHECK_EQ((int)heapPrintAsk(&g, 3000, 10, 0), (int)HPV_WAIT);
  CHECK_EQ(g.dropped, 0u);
  heapPrintPassBegin(&g, 3001);
  CHECK_EQ((int)heapPrintAsk(&g, 3001, 10, -1), (int)HPV_WRITE);
}

TEST(heapprint_degenerate_budgets_still_progress) {
  HeapPrintGate g;
  heapPrintGateInit(&g, 0, 0, 0);       // treated as one line a pass, one a second, drop at once
  heapPrintPassBegin(&g, 0);
  CHECK_EQ((int)heapPrintAsk(&g, 0, 10, -1), (int)HPV_WRITE);
  CHECK_EQ((int)heapPrintAsk(&g, 0, 10, -1), (int)HPV_WAIT);
  heapPrintPassBegin(&g, 1000);
  CHECK_EQ((int)heapPrintAsk(&g, 1000, 10, 0), (int)HPV_DROP);
}

// ---------------------------------------------------- episode-event plan

TEST(heaptrap_plan_enter_and_deeper_capture_when_the_slot_is_free) {
  uint32_t ov = 0;
  HeapEvPlan p = heapTrapOnEvent(HDE_NONE, true, true, true, 0, &ov);
  CHECK(!p.capture && !p.endRecord);
  p = heapTrapOnEvent(HDE_ENTER, true, true, true, 0, &ov);
  CHECK(p.capture);
  CHECK(!p.endRecord);
  p = heapTrapOnEvent(HDE_DEEPER, true, true, true, 1, &ov);
  CHECK(p.capture);
  p = heapTrapOnEvent(HDE_ENTER, true, false, true, 0, &ov);         // slot still printing
  CHECK(!p.capture);
  CHECK_EQ(ov, 0u);                                                  // not lost yet: retried
  p = heapTrapOnEvent(HDE_ENTER, false, true, true, 0, &ov);         // no PSRAM buffers
  CHECK(!p.capture);
  CHECK_EQ(ov, 0u);
}

TEST(heaptrap_plan_recover_writes_the_end_and_counts_losses) {
  uint32_t ov = 0;
  HeapEvPlan p = heapTrapOnEvent(HDE_RECOVER, true, true, true, 1, &ov);
  CHECK(p.endRecord);
  CHECK(!p.capture);
  CHECK_EQ(ov, 0u);
  p = heapTrapOnEvent(HDE_RECOVER, true, true, true, 0, &ov);        // never captured
  CHECK(p.endRecord);
  CHECK_EQ(ov, 1u);
  p = heapTrapOnEvent(HDE_RECOVER, true, true, false, 2, &ov);       // end slot busy
  CHECK(!p.endRecord);
  CHECK_EQ(ov, 2u);
  p = heapTrapOnEvent(HDE_RECOVER, false, true, true, 0, &ov);       // no buffers: not a loss
  CHECK(p.endRecord);
  CHECK_EQ(ov, 2u);
  p = heapTrapOnEvent(HDE_RECOVER, true, true, true, 0, nullptr);    // no counter: no crash
  CHECK(p.endRecord);
  p = heapTrapOnEvent(77, true, true, true, 0, &ov);                 // garbage event: nothing
  CHECK(!p.capture && !p.endRecord);
}

TEST(heaptrap_plan_with_the_dip_machine_busy_slot_then_free) {
  // The composition the sampler runs: ENTER finds the slot busy, the next
  // samples retry as DEEPER, and the capture lands once loop() frees it.
  HeapDip d;
  heapDipInit(&d, 16384, 4096, 4096, 3);
  uint32_t ov = 0;
  bool slotFree = false;
  int captures = 0;
  const uint32_t frees[] = {15000, 14800, 14700, 14600, 21000};
  for (unsigned i = 0; i < 5; ++i) {
    if (i == 3) slotFree = true;                                     // loop printed the last one
    const HeapDipEvent ev = heapDipStep(&d, frees[i], 100 + i);
    const HeapEvPlan p = heapTrapOnEvent(ev, true, slotFree, true, d.snaps, &ov);
    if (p.capture) { heapDipSnapTaken(&d, frees[i]); ++captures; slotFree = false; }
    if (i == 4) CHECK(p.endRecord);
  }
  CHECK_EQ(captures, 1);
  CHECK_EQ(d.snapFree, 14600u);                                      // taken at the 4th sample
  CHECK_EQ(ov, 0u);
  // An episode that never got the slot is one loss.
  slotFree = false;
  for (uint32_t f : {15000u, 14000u, 21000u}) {
    const HeapDipEvent ev = heapDipStep(&d, f, 200);
    heapTrapOnEvent(ev, true, slotFree, true, d.snaps, &ov);
  }
  CHECK_EQ(ov, 1u);
}

TEST(heaptrap_sampler_low_tracks_every_sample) {
  HeapDip d;
  heapDipInit(&d, 16384, 4096, 4096, 3);
  CHECK_EQ(d.lowestEver, 0xFFFFFFFFu);
  heapDipStep(&d, 150000, 1);
  heapDipStep(&d, 22000, 2);                                         // not a dip, still the low
  CHECK_EQ(d.lowestEver, 22000u);
  heapDipStep(&d, 900, 3);
  heapDipStep(&d, 30000, 4);
  CHECK_EQ(d.lowestEver, 900u);
}

// --------------------------------------------------------- free history

TEST(heaphist_summary_groups_oldest_first) {
  static HeapHist h;
  heapHistInit(&h);
  uint32_t fine[16], coarse[16];
  uint8_t fn = 99, cn = 99;
  heapHistSummary(&h, fine, &fn, coarse, &cn);
  CHECK_EQ((int)fn, 0);
  CHECK_EQ((int)cn, 0);
  for (uint32_t i = 0; i < 7; ++i) heapHistPush(&h, 1000 + i);
  heapHistSummary(&h, fine, &fn, coarse, &cn);
  CHECK_EQ((int)fn, 0);                                              // no whole group of 8 yet
  heapHistPush(&h, 1007);
  heapHistSummary(&h, fine, &fn, coarse, &cn);
  CHECK_EQ((int)fn, 1);
  CHECK_EQ(fine[0], 1000u);                                          // lowest of the 8
  // 136 samples, rising: the last 128 are 1008..1135, eight per group.
  for (uint32_t i = 8; i < 136; ++i) heapHistPush(&h, 1000 + i);
  heapHistSummary(&h, fine, &fn, coarse, &cn);
  CHECK_EQ((int)fn, 16);
  CHECK_EQ(fine[0], 1008u);
  CHECK_EQ(fine[1], 1016u);
  CHECK_EQ(fine[15], 1128u);
  // Coarse: buckets of 32 samples, four buckets a value. 136 samples = 4
  // whole buckets = one value, the lowest of the first 128 samples.
  CHECK_EQ((int)cn, 1);
  CHECK_EQ(coarse[0], 1000u);
}

TEST(heaphist_coarse_covers_two_seconds_and_finds_a_spike) {
  static HeapHist h;
  heapHistInit(&h);
  for (uint32_t i = 0; i < 3000; ++i) heapHistPush(&h, (i == 2500) ? 744u : 150000u);
  uint32_t fine[16], coarse[16];
  uint8_t fn, cn;
  heapHistSummary(&h, fine, &fn, coarse, &cn);
  CHECK_EQ((int)cn, 16);
  // 3000 samples = 93 whole buckets (2976); the last 64 buckets are 29..92,
  // values of four: 29-32, ..., 89-92. Sample 2500 is in bucket 78, which is
  // in the value for buckets 77-80, the 13th (index 12).
  for (int i = 0; i < 16; ++i) CHECK_EQ(coarse[i], i == 12 ? 744u : 150000u);
  for (int i = 0; i < 16; ++i) CHECK_EQ(fine[i], 150000u);          // the spike is 500 ms old
}

// ------------------------------------------------------------ event log

TEST(heapevlog_records_each_transition_once) {
  static HeapEvLog l;
  heapEvLogInit(&l);
  heapEvLogStep(&l, 100, HT_BUSY_FEEDER, nullptr, nullptr, HT_ROUTE_NONE);
  heapEvLogStep(&l, 101, HT_BUSY_FEEDER, nullptr, nullptr, HT_ROUTE_NONE);   // no change
  heapEvLogStep(&l, 300, HT_BUSY_ROUTE, nullptr, nullptr, HT_ROUTE_NONE);    // feeder off, route on
  heapEvLogStep(&l, 400, HT_BUSY_ROUTE, &kA, "route", HT_ROUTE_NONE);
  heapEvLogStep(&l, 500, HT_BUSY_ROUTE, &kB, "wx", HT_ROUTE_NONE);          // straight to another
  heapEvLogStep(&l, 600, HT_BUSY_ROUTE, nullptr, "ignored", WR_METRICS);
  heapEvLogStep(&l, 610, HT_BUSY_ROUTE, nullptr, nullptr, HT_ROUTE_NONE);
  HeapEvRec r[16];
  const unsigned n = heapEvLogCopy(&l, r, 16);
  CHECK_EQ(n, 9u);
  CHECK(r[0].ms == 100 && r[0].kind == HEK_FEEDER && r[0].on == 1);
  CHECK(r[1].ms == 300 && r[1].kind == HEK_FEEDER && r[1].on == 0);         // bit order
  CHECK(r[2].ms == 300 && r[2].kind == HEK_ROUTE && r[2].on == 1);
  CHECK(r[3].ms == 400 && r[3].kind == HEK_TLS && r[3].on == 1);
  CHECK_EQ((const char*)r[3].who, "route");
  CHECK(r[4].ms == 500 && r[4].kind == HEK_TLS && r[4].on == 0);
  CHECK_EQ((const char*)r[4].who, "route");                                 // who released
  CHECK(r[5].kind == HEK_TLS && r[5].on == 1);
  CHECK_EQ((const char*)r[5].who, "wx");
  CHECK(r[6].ms == 600 && r[6].kind == HEK_TLS && r[6].on == 0);
  CHECK_EQ((const char*)r[6].who, "wx");
  CHECK(r[7].ms == 600 && r[7].kind == HEK_WEB && r[7].on == 1 && r[7].arg == WR_METRICS);
  CHECK(r[8].ms == 610 && r[8].kind == HEK_WEB && r[8].on == 0 && r[8].arg == WR_METRICS);
  CHECK_EQ(heapEvLogCopy(&l, r, 2), 2u);                                    // the newest two
  CHECK_EQ(r[0].ms, 600u);
  CHECK(r[1].kind == HEK_WEB && r[1].on == 0);
  CHECK_EQ(heapEvLogCopy(&l, nullptr, 4), 0u);
}

TEST(heapevlog_keeps_the_newest_and_names_safely) {
  static HeapEvLog l;
  heapEvLogInit(&l);
  for (uint32_t i = 0; i < 40; ++i)
    heapEvLogStep(&l, i, (i & 1) ? HT_BUSY_MAP : 0, nullptr, nullptr, HT_ROUTE_NONE);
  CHECK_EQ(l.n, 39u);                       // 39 toggles (the first sample has no change)
  HeapEvRec r[40];
  CHECK_EQ(heapEvLogCopy(&l, r, 40), 32u);  // AR_HEAPTRAP_EVENTS
  CHECK_EQ(r[0].ms, 8u);                    // the oldest kept: the 8th of 39
  CHECK_EQ(r[31].ms, 39u);
  heapEvLogStep(&l, 50, HT_BUSY_MAP, &kA, "0123456789abcdefXYZ", HT_ROUTE_NONE);
  heapEvLogStep(&l, 60, HT_BUSY_MAP, &kB, nullptr, HT_ROUTE_NONE);
  heapEvLogCopy(&l, r, 3);
  CHECK_EQ((const char*)r[0].who, "0123456789abcde");                       // bounded
  CHECK_EQ((const char*)r[1].who, "0123456789abcde");                       // its release
  CHECK_EQ((const char*)r[2].who, "?");                                     // no name given
}

// ------------------------------------------------- per-TLS-session low

TEST(heaptls_session_low_and_metrics) {
  HeapTlsWatch w;
  heapTlsWatchInit(&w, 20480);
  CHECK_EQ(w.lowestSession, 0u);
  CHECK_EQ((int)heapTlsWatchStep(&w, nullptr, nullptr, 150000, 900), (int)HTE_NONE);
  CHECK_EQ((int)heapTlsWatchStep(&w, &kA, "route", 40000, 1000), (int)HTE_GRANT);
  CHECK_EQ((int)heapTlsWatchStep(&w, &kA, "route", 30000, 1100), (int)HTE_NONE);
  heapTlsWatchStep(&w, &kA, "route", 21000, 1200);
  heapTlsWatchStep(&w, &kA, "route", 25000, 1300);
  CHECK_EQ((int)heapTlsWatchStep(&w, nullptr, nullptr, 140000, 1500), (int)HTE_RELEASE);
  CHECK_EQ(w.endLow, 21000u);
  CHECK_EQ(w.endDurMs, 500u);
  CHECK_EQ((const char*)w.endName, "route");
  CHECK_EQ(w.sessions, 1u);
  CHECK_EQ(w.lowestSession, 21000u);        // airradar_tls_session_low_bytes
  CHECK_EQ(w.lowSessions, 0u);              // 21000 is not under 20480
  heapTlsWatchStep(&w, &kB, "wx", 30000, 2000);
  heapTlsWatchStep(&w, &kB, "wx", 19000, 2001);
  // Straight to another holder: the first session ends here...
  CHECK_EQ((int)heapTlsWatchStep(&w, &kA, "iss", 35000, 2400), (int)HTE_RELEASE);
  CHECK_EQ(w.endLow, 19000u);
  CHECK_EQ((const char*)w.endName, "wx");
  CHECK_EQ(w.lowSessions, 1u);              // airradar_tls_low_sessions_total
  CHECK_EQ(w.lowestSession, 19000u);
  // ...and the next sample opens the new one.
  CHECK_EQ((int)heapTlsWatchStep(&w, &kA, "iss", 36000, 2401), (int)HTE_GRANT);
  CHECK_EQ((const char*)w.name, "iss");
  CHECK_EQ((int)heapTlsWatchStep(&w, nullptr, nullptr, 36000, 2500), (int)HTE_RELEASE);
  CHECK_EQ(w.endLow, 36000u);
  CHECK_EQ(w.sessions, 3u);
  CHECK_EQ(w.lowestSession, 19000u);
}

// ------------------------------------------- the allocator's minimum

TEST(heapmin_capture_wanted_steps_and_respects_the_sampler) {
  HeapMinCap c;
  heapMinCapInit(&c, 4096);
  CHECK(!heapMinCaptureWanted(&c, 19000, true, true));               // the sampler captures itself
  CHECK(!heapMinCaptureWanted(&c, 19000, false, false));             // slot busy
  CHECK(heapMinCaptureWanted(&c, 19000, false, true));
  CHECK(!heapMinCaptureWanted(&c, 18000, false, true));              // not a step lower
  CHECK(!heapMinCaptureWanted(&c, 14905, false, true));
  CHECK(heapMinCaptureWanted(&c, 14904, false, true));               // 19000 - 4096
  CHECK_EQ(c.lastCap, 14904u);
  CHECK(heapMinCaptureWanted(&c, 500, false, true));
  CHECK(!heapMinCaptureWanted(&c, 0, false, true));                  // 500 - 4096 would wrap
}

TEST(heapmin_unseen_counts_only_lows_the_sampler_missed) {
  // Every loop pass reports whether the sampler saw a dip since the last
  // pass; a new-min line uses that pass's answer.
  HeapUnseen u{};
  CHECK(!heapDipSeenPass(&u, 0, false));
  CHECK(!heapMinUnseen(&u, 18000, 16384, false));                    // above the threshold
  CHECK(heapMinUnseen(&u, 15000, 16384, false));                     // no episode: missed
  CHECK_EQ(u.count, 1u);                                             // airradar_heap_unseen_lows_total
  CHECK(heapDipSeenPass(&u, 1, false));                              // an episode began and ended
  CHECK(!heapMinUnseen(&u, 900, 16384, true));                       // ...in this pass: seen
  CHECK(heapDipSeenPass(&u, 1, true));                               // one open now: seen
  CHECK(!heapDipSeenPass(&u, 1, false));                             // later passes: nothing new
  // An episode hours ago must not hide a short dip now (round 1 compared
  // with the episode count at the previous new-min line, so it did).
  CHECK(!heapDipSeenPass(&u, 1, false));
  CHECK(heapMinUnseen(&u, 700, 16384, false));
  CHECK_EQ(u.count, 2u);
  CHECK_EQ(u.lastEpisodes, 1u);
}

TEST(heaptrap_min_capture_skips_a_dip_the_sampler_already_captured) {
  // The self-test's dip: the episode opens and closes while loop() is held,
  // so the first pass after it sees the new minimum and the closed episode
  // together. The dip has its own capture; the minimum asks for none.
  HeapUnseen u{};
  HeapMinCap c;
  heapMinCapInit(&c, 4096);
  heapDipSeenPass(&u, 0, false);
  const bool seen = heapDipSeenPass(&u, 1, false);
  CHECK(seen);
  CHECK(!heapMinCaptureWanted(&c, 12900, seen, true));
  CHECK(!heapDipSeenPass(&u, 1, false));
  CHECK(heapMinCaptureWanted(&c, 18000, false, true));               // a near-dip, no episode
}

TEST(heaptrap_pc_fixup_matches_idf) {
  CHECK_EQ(heapTrapPcFixup(0xC2001234u), 0x42001231u);
  CHECK_EQ(heapTrapPcFixup(0x80376020u), 0x4037601Du);
  CHECK_EQ(heapTrapPcFixup(0x42001234u), 0x42001231u);
  CHECK_EQ(heapTrapPcFixup(0u), 0u);
  CHECK_EQ(heapTrapPcFixup(2u), 0u);                                 // never wraps below zero
}
