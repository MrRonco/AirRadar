// Host tests for logic/heap_trap_q (rule 44): the hand-over from the heap
// trap's sampler to loop(). RC8's 24 h soak (HIL 32 b) lost the third of
// three dips inside one TLS session because the single snapshot slot was
// still being printed. These run the real dip machine, the real event plan
// and the real print gate, and model only the formatter (a capture is 40
// lines, an end record 3, a session record 1). Expected values are written
// out (rule 27): the capacities below are the design's numbers (8 captures,
// 8 end records, 4 sessions, the first capture of 4 episodes guaranteed),
// not constants read back from config.h.
//
// Labels: "S<episode>.<index>" a capture, "E<episode>" an end record
// ("E<episode>~<n>" when it reports n skipped deeper captures), "T<n>" a
// TLS session record.
#include "minitest.h"
#include "logic/heap_trap.h"
#include "logic/heap_trap_ctx.h"
#include "logic/heap_trap_q.h"
#include <string>
#include <vector>

namespace {

constexpr unsigned kSnapLines = 40, kEndLines = 3, kSessLines = 1;

// The sampler and loop(), as svc/heaptrap.cpp and heaptrap_print.cpp run
// them, with each record's payload reduced to a label.
struct Sim {
  HeapDip dip;
  HeapHandover ho;
  HeapHoReader rd;
  HeapPrintGate gate;
  bool buffers = true;
  std::string snapLabel[AR_HEAPTRAP_Q_MAX], endLabel[AR_HEAPTRAP_Q_MAX],
      sessLabel[AR_HEAPTRAP_Q_MAX];
  std::vector<std::string> out;    // every line printed, "<label>/<line>"
  std::vector<std::string> done;   // every record whose last line went out
  unsigned sessions = 0;
  unsigned snapLines = kSnapLines;

  Sim() {
    heapDipInit(&dip, 16384, 4096, 4096, 3);   // the shipped constants, spelled out
    heapHoInit(&ho);
    heapHoReaderInit(&rd);
    heapPrintGateInit(&gate, 2, 40, 2000, 50);
  }

  // One sampler tick (onEvent in svc/heaptrap.cpp).
  void sample(uint32_t freeBytes, uint32_t nowMs) {
    const HeapDipEvent ev = heapDipStep(&dip, freeBytes, nowMs);
    const HeapEvPlan p = heapTrapOnEvent(&ho, ev, buffers, &dip);
    if (p.capture) {
      const unsigned index = dip.snaps + 1u;
      snapLabel[p.snapSlot] = "S" + std::to_string(dip.episodes) + "." + std::to_string(index);
      heapDipSnapTaken(&dip, freeBytes);
      heapHoPublish(&ho, HOK_SNAP, index == 1);
    }
    if (p.endRecord) {
      endLabel[p.endSlot] = "E" + std::to_string(dip.episodes) +
                            (p.deeperMissed ? "~" + std::to_string(p.deeperMissed) : "");
      heapHoPublish(&ho, HOK_END);
    }
  }

  // A low TLS session ended (sampleContext in svc/heaptrap.cpp).
  bool session() {
    const int slot = heapHoReserve(&ho, HOK_SESS, true);
    if (slot < 0) return false;
    sessLabel[slot] = "T" + std::to_string(++sessions);
    heapHoPublish(&ho, HOK_SESS);
    return true;
  }

  // A whole episode: below the threshold for `lowMs` samples, then back.
  void episode(uint32_t* nowMs, uint32_t lowMs = 5, uint32_t lowFree = 15000) {
    for (uint32_t i = 0; i < lowMs; ++i) sample(lowFree, (*nowMs)++);
    sample(30000, (*nowMs)++);
  }

  // A deep episode: the edge at 15,000, then 10,000, 5,000 and 1,000, each
  // 4 K below the last capture, so it earns all three captures.
  void deepEpisode(uint32_t* nowMs) {
    for (uint32_t f : {15000u, 10000u, 5000u, 1000u}) sample(f, (*nowMs)++);
    sample(30000, (*nowMs)++);
  }

  // One loop() pass of the printer (printRecords in heaptrap_print.cpp),
  // through the real gate with no host listening (every line is written).
  void pass(uint32_t nowMs) {
    heapPrintPassBegin(&gate, nowMs);
    for (;;) {
      unsigned slot = 0;
      const uint8_t k = heapHoReadNext(&ho, &rd, &slot);
      if (k == HOK_NONE) return;
      const unsigned n = k == HOK_SNAP ? snapLines : k == HOK_END ? kEndLines : kSessLines;
      const std::string& lab = k == HOK_SNAP ? snapLabel[slot]
                               : k == HOK_END ? endLabel[slot] : sessLabel[slot];
      if (rd.line >= n) {
        done.push_back(lab);
        heapHoReadDone(&ho, &rd);
        continue;
      }
      if (heapPrintAsk(&gate, nowMs, 64, nullptr, nullptr) != HPV_WRITE) return;
      out.push_back(lab + "/" + std::to_string(rd.line));
      heapHoReadAdvance(&rd);
    }
  }

  // loop() running every 5 ms from nowMs until the hand-over is empty.
  void drain(uint32_t* nowMs) {
    for (int guard = 0; guard < 100000 && !heapHoIdle(&ho); ++guard, *nowMs += 5) pass(*nowMs);
  }
};

std::string joined(const std::vector<std::string>& v) {
  std::string s;
  for (const auto& e : v) s += (s.empty() ? "" : " ") + e;
  return s;
}

// Every record's lines went out together, first to last: no record's lines
// are split by another's.
bool contiguous(const std::vector<std::string>& lines) {
  std::string cur;
  unsigned next = 0;
  for (const auto& l : lines) {
    const size_t at = l.find('/');
    const std::string lab = l.substr(0, at);
    const unsigned n = (unsigned)std::stoul(l.substr(at + 1));
    if (n == 0) { cur = lab; next = 1; continue; }
    if (lab != cur || n != next) return false;
    ++next;
  }
  return true;
}

}  // namespace

// ------------------------------------------------------------- the burst

TEST(heapho_four_back_to_back_episodes_lose_nothing) {
  // loop() prints nothing meanwhile (the self-test holds it; in the field
  // the gate's 40 lines a second are spent): four captures and their ends
  // must all wait.
  Sim s;
  uint32_t now = 1000;
  for (int e = 0; e < 4; ++e) s.episode(&now);
  CHECK_EQ(s.dip.episodes, 4u);
  CHECK_EQ(s.ho.overflow, 0u);
  CHECK_EQ(heapHoPending(&s.ho, HOK_SNAP), 4u);
  CHECK_EQ(heapHoPending(&s.ho, HOK_END), 4u);
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 E1 S2.1 E2 S3.1 E3 S4.1 E4"));
  CHECK(contiguous(s.out));
  CHECK_EQ(s.out.size(), (size_t)(4 * kSnapLines + 4 * kEndLines));
  CHECK_EQ(s.ho.overflow, 0u);
}

TEST(heapho_eight_shallow_episodes_wait_and_a_ninth_is_counted) {
  // Eight captures and eight ends fit; the ninth episode finds both rings
  // full, so its capture and its end record are each one loss.
  Sim s;
  uint32_t now = 1000;
  for (int e = 0; e < 8; ++e) s.episode(&now);
  CHECK_EQ(s.ho.overflow, 0u);
  CHECK_EQ(heapHoPending(&s.ho, HOK_SNAP), 8u);
  CHECK_EQ(heapHoPending(&s.ho, HOK_END), 8u);
  s.episode(&now);
  CHECK_EQ(s.dip.episodes, 9u);
  CHECK_EQ(s.ho.overflow, 2u);
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 E1 S2.1 E2 S3.1 E3 S4.1 E4 S5.1 E5 S6.1 E6 "
                                       "S7.1 E7 S8.1 E8"));
  CHECK(contiguous(s.out));
}

TEST(heapho_a_deep_first_episode_does_not_crowd_out_the_next_three) {
  // Review round 1, M-1: episode 1 takes its edge and two deeper captures;
  // episodes 2-4 follow before loop() has printed any of it. With round 0's
  // reserve of one slot this lost episodes 3 and 4 (overflow 2).
  Sim s;
  uint32_t now = 1000;
  s.deepEpisode(&now);
  CHECK_EQ(s.dip.snaps, 3u);
  for (int e = 0; e < 3; ++e) s.episode(&now);
  CHECK_EQ(s.ho.overflow, 0u);
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 S1.2 S1.3 E1 S2.1 E2 S3.1 E3 S4.1 E4"));
  CHECK(contiguous(s.out));
}

TEST(heapho_four_deep_episodes_all_keep_their_edges) {
  // The worst case for the guarantee: every episode is deep. Deeper
  // captures stop where they would take a slot held for a later edge.
  Sim s;
  uint32_t now = 1000;
  for (int e = 0; e < 4; ++e) s.deepEpisode(&now);
  CHECK_EQ(s.ho.overflow, 0u);
  CHECK_EQ(heapHoPending(&s.ho, HOK_SNAP), 8u);
  CHECK_EQ(s.ho.deeperSkipped, 4u);                  // episodes 3 and 4: two levels each
  s.episode(&now);                                   // a fifth: no slot left
  CHECK_EQ(s.ho.overflow, 1u);                       // its capture; its end record waits
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 S1.2 S1.3 E1 S2.1 S2.2 S2.3 E2 S3.1 E3~2 "
                                       "S4.1 E4~2 E5"));
  CHECK(contiguous(s.out));
}

TEST(heapho_rc8_soak_three_dips_in_one_session_lose_nothing) {
  // HIL 32 (b), 15:26:20: route session #348 collapsed at +0 ms (7 ms
  // below), +330 ms (14 ms) and once more while loop() was still printing
  // #2 -- RC8 lost that one, and its end, as heaptrap_overflow_total 2.
  // loop() runs every 5 ms through the real gate (2 a pass, 40 a second).
  // #1.1 printed 33 lines (6 + 12 events + the task count + 14 tasks).
  // Against RC8's one slot of each this replay loses exactly what the field
  // lost: #3's capture and its end record, overflow 2.
  Sim s;
  s.snapLines = 33;
  uint32_t now = 10000;
  uint32_t t = now;
  auto runTo = [&](uint32_t until, uint32_t freeBytes) {
    for (; t < until; ++t) {
      s.sample(freeBytes, t);
      if (t % 5 == 0) s.pass(t);
    }
  };
  runTo(now + 100, 70000);
  runTo(now + 107, 15256);                           // dip #1
  runTo(now + 330, 70000);
  runTo(now + 344, 15472);                           // dip #2
  runTo(now + 700, 70000);
  CHECK(heapHoPending(&s.ho, HOK_SNAP) > 0);         // #2 is still being printed
  runTo(now + 710, 15000);                           // dip #3
  runTo(now + 4000, 70000);
  CHECK_EQ(s.dip.episodes, 3u);
  CHECK_EQ(s.ho.overflow, 0u);
  CHECK_EQ(joined(s.done), std::string("S1.1 E1 S2.1 E2 S3.1 E3"));
  CHECK(contiguous(s.out));
}

// ------------------------------------------------------------- the order

TEST(heapho_an_end_record_finishes_before_the_next_capture_prints) {
  // RC8 printed the snapshot slot first on every pass, so a capture taken
  // while the previous episode's end record was half printed cut in front
  // of that record's history lines.
  Sim s;
  uint32_t now = 1000;
  s.episode(&now);
  // Print the capture and the first two lines of its end record.
  while (s.out.empty() || s.out.back() != "E1/1") { s.pass(now); now += 5; }
  CHECK_EQ(heapHoPending(&s.ho, HOK_SNAP), 0u);
  s.episode(&now);                                   // #2 takes the freed slot
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 E1 S2.1 E2"));
  CHECK(contiguous(s.out));
}

TEST(heapho_a_late_edge_capture_still_precedes_its_end) {
  // An episode finds every capture slot full; loop() frees one while it is
  // still below, so its edge is taken late -- and prints before its end.
  Sim s;
  uint32_t now = 1000;
  for (int e = 0; e < 8; ++e) s.episode(&now);
  s.sample(15000, now++);                            // #9 begins: no slot
  CHECK_EQ(s.dip.snaps, 0u);
  while (heapHoPending(&s.ho, HOK_SNAP) == 8) { s.pass(now); s.sample(15000, now++); }
  CHECK_EQ(s.dip.snaps, 1u);                         // retried, and taken
  s.sample(30000, now++);
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 E1 S2.1 E2 S3.1 E3 S4.1 E4 S5.1 E5 S6.1 E6 "
                                       "S7.1 E7 S8.1 E8 S9.1 E9"));
  CHECK(contiguous(s.out));
  CHECK_EQ(s.ho.overflow, 0u);
}

TEST(heapho_sessions_print_in_the_stream_where_they_ended) {
  Sim s;
  uint32_t now = 1000;
  s.episode(&now);
  CHECK(s.session());
  s.episode(&now);
  CHECK(s.session());
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 E1 T1 S2.1 E2 T2"));
  CHECK(contiguous(s.out));
}

TEST(heapho_a_record_published_during_the_scan_waits_its_turn) {
  // Review round 1, L-1. loop() scans the rings one after another, and the
  // sampler (priority 2, same core) can publish between two reads: a
  // capture into a ring already scanned, then its end into one not yet
  // scanned. loop() reads how many records were published BEFORE it scans
  // and considers only those, so the end cannot be seen without its capture.
  HeapHandover h;
  heapHoInit(&h);
  HeapHoReader r;
  heapHoReaderInit(&r);
  h.seq = 7;
  h.published = 7;                                   // records 0..6, all printed
  // The end record, numbered 7, became visible after loop() read
  // `published` (7): the capture before it was published into a ring
  // loop() had already passed. Nothing may print this round.
  CHECK(heapHoReserve(&h, HOK_END, true) >= 0);
  h.q[HOK_END].seq[h.q[HOK_END].head % h.q[HOK_END].cap] = 7;
  h.q[HOK_END].head++;
  unsigned slot = 0;
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_NONE);
  h.published = 8;                                   // the next round sees it
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_END);
  heapHoReadDone(&h, &r);
  // The ordinary path keeps `published` in step.
  heapHoReserve(&h, HOK_SNAP, true);
  heapHoPublish(&h, HOK_SNAP, true);
  CHECK_EQ(h.published, h.seq);
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_SNAP);
}

// ------------------------------------------------------- deeper captures

TEST(heapho_a_lone_deep_dip_keeps_all_three_captures) {
  // With the rings empty the guarantee costs a single dip nothing (RC8 took
  // up to three captures of one episode, and still does).
  Sim s;
  uint32_t now = 1000;
  s.deepEpisode(&now);
  CHECK_EQ(s.dip.snaps, 3u);
  CHECK_EQ(s.ho.deeperSkipped, 0u);
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("S1.1 S1.2 S1.3 E1"));
  CHECK(contiguous(s.out));
}

TEST(heapho_spare_slots_are_those_beyond_the_next_edges) {
  HeapHandover h;
  heapHoInit(&h);
  CHECK_EQ(heapHoSpare(&h), 4u);                     // 8 free, 4 held for edges
  heapHoReserve(&h, HOK_SNAP, true);
  heapHoPublish(&h, HOK_SNAP, true);                 // an edge: one fewer to hold
  CHECK_EQ(heapHoSpare(&h), 4u);
  heapHoReserve(&h, HOK_SNAP, false);
  heapHoPublish(&h, HOK_SNAP, false);                // a deeper capture: a spare spent
  CHECK_EQ(heapHoSpare(&h), 3u);
  for (int i = 0; i < 3; ++i) {                      // three more edges
    heapHoReserve(&h, HOK_SNAP, true);
    heapHoPublish(&h, HOK_SNAP, true);
  }
  CHECK_EQ(heapHoFree(&h, HOK_SNAP), 3u);
  CHECK_EQ(heapHoSpare(&h), 3u);                     // four edges wait: none held
  HeapHoReader r;
  heapHoReaderInit(&r);
  unsigned slot = 0;
  heapHoReadNext(&h, &r, &slot);
  heapHoReadDone(&h, &r);                            // the first edge printed
  CHECK_EQ(heapHoSpare(&h), 3u);                     // a slot back, and one edge to hold
}

TEST(heapho_skipped_deeper_captures_are_counted_apart_from_overflow) {
  // Review round 1, M-2: a deeper capture that a slot held for an edge (or
  // a full ring) prevented is counted in deeperSkipped -- once per level the
  // fall earned, at the episode's end -- never in overflow, and the end
  // record says how many.
  Sim s;
  uint32_t now = 1000;
  for (int e = 0; e < 4; ++e) s.deepEpisode(&now);
  CHECK_EQ(s.ho.deeperSkipped, 4u);
  CHECK_EQ(s.ho.overflow, 0u);
  // A deep episode with no capture at all is an overflow, not a skip.
  s.deepEpisode(&now);
  CHECK_EQ(s.ho.overflow, 1u);
  CHECK_EQ(s.ho.deeperSkipped, 4u);
  // Without buffers nothing was capturable: nothing is skipped either.
  Sim n;
  n.buffers = false;
  n.deepEpisode(&now);
  CHECK_EQ(n.ho.deeperSkipped, 0u);
  CHECK_EQ(n.ho.overflow, 0u);
}

// ---------------------------------------------------- loss, every path

TEST(heapho_every_lost_record_is_counted) {
  // (1) An episode that ends with no capture while there are buffers.
  {
    Sim s;
    uint32_t now = 1000;
    for (int e = 0; e < 4; ++e) s.deepEpisode(&now);  // 8 captures, 4 ends
    CHECK_EQ(s.ho.overflow, 0u);
    s.episode(&now);
    CHECK_EQ(s.ho.overflow, 1u);
  }
  // (2) An end record that finds its ring full: eight wait, the ninth is lost.
  {
    Sim s;
    s.buffers = false;                               // no capture expected, none lost
    uint32_t now = 1000;
    for (int e = 0; e < 8; ++e) s.episode(&now);
    CHECK_EQ(s.ho.overflow, 0u);
    CHECK_EQ(heapHoPending(&s.ho, HOK_END), 8u);
    s.episode(&now);
    CHECK_EQ(s.ho.overflow, 1u);
    s.episode(&now);
    CHECK_EQ(s.ho.overflow, 2u);
  }
  // (3) A new-minimum capture that finds no spare slot: the ring is full...
  {
    HeapHandover h;
    heapHoInit(&h);
    for (int i = 0; i < 8; ++i) {
      CHECK(heapHoReserve(&h, HOK_SNAP, true) >= 0);
      heapHoPublish(&h, HOK_SNAP, true);
    }
    CHECK_EQ(heapHoReserveMin(&h), -1);
    CHECK_EQ(h.overflow, 1u);
    // (4) An optional record (a deeper capture) is skipped, not counted.
    CHECK_EQ(heapHoReserve(&h, HOK_SNAP, false), -1);
    CHECK_EQ(h.overflow, 1u);
  }
  // ...or every free slot is held for an edge (review round 1, L-2).
  {
    HeapHandover h;
    heapHoInit(&h);
    for (int i = 0; i < 4; ++i) {                    // four min captures spend the spares
      CHECK(heapHoReserveMin(&h) >= 0);
      heapHoPublish(&h, HOK_SNAP, false);
    }
    CHECK_EQ(heapHoFree(&h, HOK_SNAP), 4u);
    CHECK_EQ(heapHoSpare(&h), 0u);
    CHECK_EQ(heapHoReserveMin(&h), -1);              // the four left are the edges'
    CHECK_EQ(h.overflow, 1u);
  }
  // (5) A low TLS session that finds its ring full: four wait.
  {
    Sim s;
    for (int i = 0; i < 4; ++i) CHECK(s.session());
    CHECK_EQ(s.ho.overflow, 0u);
    CHECK(!s.session());
    CHECK_EQ(s.ho.overflow, 1u);
  }
  // (6) An edge that cannot get a slot yet is retried, not counted, until
  // its episode ends without one.
  {
    Sim s;
    uint32_t now = 1000;
    for (int e = 0; e < 8; ++e) s.episode(&now);
    s.buffers = true;
    for (int i = 0; i < 50; ++i) s.sample(15000, now++);
    CHECK_EQ(s.ho.overflow, 0u);
    s.sample(30000, now++);
    CHECK_EQ(s.ho.overflow, 2u);                     // its capture, and its end (8 wait)
  }
}

TEST(heapho_without_buffers_nothing_is_captured_or_lost) {
  Sim s;
  s.buffers = false;
  uint32_t now = 1000;
  s.episode(&now);
  CHECK_EQ(heapHoPending(&s.ho, HOK_SNAP), 0u);
  CHECK_EQ(s.ho.overflow, 0u);
  s.drain(&now);
  CHECK_EQ(joined(s.done), std::string("E1"));
}

TEST(heapho_plan_for_each_event) {
  HeapHandover h;
  heapHoInit(&h);
  HeapDip d;
  heapDipInit(&d, 16384, 4096, 4096, 3);
  HeapEvPlan p = heapTrapOnEvent(&h, HDE_NONE, true, &d);
  CHECK(!p.capture && !p.endRecord);
  p = heapTrapOnEvent(&h, HDE_ENTER, true, &d);
  CHECK(p.capture && !p.endRecord);
  CHECK_EQ((unsigned)p.snapSlot, 0u);
  heapHoPublish(&h, HOK_SNAP, true);
  d.snaps = 1;
  p = heapTrapOnEvent(&h, HDE_DEEPER, true, &d);     // spares left: may take one
  CHECK(p.capture);
  CHECK_EQ((unsigned)p.snapSlot, 1u);
  heapHoPublish(&h, HOK_SNAP, false);
  d.snaps = 2;
  p = heapTrapOnEvent(&h, HDE_RECOVER, true, &d);
  CHECK(p.endRecord && !p.capture);
  CHECK_EQ((unsigned)p.endSlot, 0u);
  heapHoPublish(&h, HOK_END);
  CHECK_EQ(h.overflow, 0u);
  p = heapTrapOnEvent(&h, 77, true, &d);             // garbage event: nothing
  CHECK(!p.capture && !p.endRecord);
  p = heapTrapOnEvent(&h, HDE_RECOVER, true, nullptr);   // no machine: no crash, no count
  CHECK(p.endRecord);
  CHECK_EQ(h.overflow, 0u);
}

// --------------------------------------------------------- the rings

TEST(heapho_ring_indices_and_sequence_survive_wrap) {
  HeapHandover h;
  heapHoInit(&h);
  for (unsigned k = 0; k < HOK_N; ++k) h.q[k].head = h.q[k].tail = UINT32_MAX - 2;
  h.seq = h.published = UINT32_MAX - 1;
  HeapHoReader r;
  heapHoReaderInit(&r);
  std::string order;
  for (int round = 0; round < 6; ++round) {
    CHECK(heapHoReserve(&h, HOK_END, true) >= 0);
    heapHoPublish(&h, HOK_END);                      // seq ... MAX-1, MAX, 0, 1 ...
    CHECK(heapHoReserve(&h, HOK_SNAP, true) >= 0);
    heapHoPublish(&h, HOK_SNAP, true);
    for (int i = 0; i < 2; ++i) {
      unsigned slot = 99;
      const uint8_t k = heapHoReadNext(&h, &r, &slot);
      CHECK(k != HOK_NONE);
      CHECK(slot < AR_HEAPTRAP_Q_MAX);
      order += k == HOK_END ? 'E' : 'S';
      heapHoReadDone(&h, &r);
    }
  }
  CHECK_EQ(order, std::string("ESESESESESES"));
  CHECK(heapHoIdle(&h));
  CHECK_EQ(h.overflow, 0u);
}

TEST(heapho_slots_are_reused_in_ring_order) {
  HeapHandover h;
  heapHoInit(&h);
  CHECK_EQ(heapHoFree(&h, HOK_SNAP), 8u);
  CHECK_EQ(heapHoFree(&h, HOK_END), 8u);
  CHECK_EQ(heapHoFree(&h, HOK_SESS), 4u);
  CHECK_EQ(heapHoFree(&h, 9), 0u);                   // unknown kind
  CHECK_EQ(heapHoPending(&h, 9), 0u);
  CHECK_EQ(heapHoReserve(&h, 9, true), -1);          // not a record: not counted
  CHECK_EQ(h.overflow, 0u);
  heapHoPublish(&h, 9);                              // ignored
  CHECK(heapHoIdle(&h));
  HeapHoReader r;
  heapHoReaderInit(&r);
  for (int i = 0; i < 20; ++i) {
    const int slot = heapHoReserve(&h, HOK_SNAP, true);
    CHECK_EQ(slot, i % 8);
    heapHoPublish(&h, HOK_SNAP, true);
    unsigned got = 99;
    CHECK_EQ((int)heapHoReadNext(&h, &r, &got), (int)HOK_SNAP);
    CHECK_EQ(got, (unsigned)(i % 8));
    heapHoReadDone(&h, &r);
  }
}

TEST(heapho_reader_keeps_its_place_and_ignores_misuse) {
  HeapHandover h;
  heapHoInit(&h);
  HeapHoReader r;
  heapHoReaderInit(&r);
  unsigned slot = 7;
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_NONE);
  heapHoReadDone(&h, &r);                            // nothing in hand: no-op
  heapHoReadAdvance(&r);
  CHECK(heapHoIdle(&h));
  heapHoReserve(&h, HOK_SESS, true);
  heapHoPublish(&h, HOK_SESS);
  heapHoReaderInit(&r);
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_SESS);
  CHECK_EQ(r.line, 0u);
  heapHoReadAdvance(&r);
  // A newer record does not take over the one in hand.
  heapHoReserve(&h, HOK_SNAP, true);
  heapHoPublish(&h, HOK_SNAP, true);
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_SESS);
  CHECK_EQ(r.line, 1u);
  heapHoReadDone(&h, &r);
  CHECK_EQ((int)heapHoReadNext(&h, &r, &slot), (int)HOK_SNAP);
  CHECK_EQ(r.line, 0u);
  heapHoReadDone(&h, &r);
  CHECK(heapHoIdle(&h));
}
