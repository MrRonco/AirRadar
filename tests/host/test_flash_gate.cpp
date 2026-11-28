// Host tests for logic/flash_gate (R2-C8): the optional FATFS writers wait
// for a quiet bus instead of stacking their stalls on another writer's.
// Since v7.3.0 the map cache is the only writer (logos and routes are RAM
// only, rule 22); the three-writer scenarios stay as tests of the gate's
// arithmetic, which the map's open still runs through.
#include "minitest.h"
#include "logic/flash_gate.h"

TEST(flash_gate_quiet_until_an_op_then_for_the_guard) {
  FlashGate g;
  flashGateInit(g);
  CHECK(flashGateQuiet(g, 0, 5000));          // nothing yet, even at boot
  CHECK(flashGateQuiet(g, 123456, 5000));
  flashGateNote(g, 10000);
  CHECK(!flashGateQuiet(g, 10000, 5000));
  CHECK(!flashGateQuiet(g, 14999, 5000));
  CHECK(flashGateQuiet(g, 15000, 5000));
  // A chunked map write notes every chunk: the guard runs from the last one.
  flashGateNote(g, 20000);
  flashGateNote(g, 20050);
  CHECK(!flashGateQuiet(g, 25000, 5000));
  CHECK(flashGateQuiet(g, 25050, 5000));
}

TEST(flash_gate_survives_millis_wrap) {
  FlashGate g;
  flashGateInit(g);
  flashGateNote(g, 0xFFFFF000u);
  CHECK(!flashGateQuiet(g, 0x00000100u, 5000));   // 0x1100 ms later
  CHECK(flashGateQuiet(g, 0x00000400u, 5000));    // 0x1400 = 5120 ms later
}

// Rule 22 in the shape the review asked about: a logo save, a route flush and
// a map write all wanting the bus within seconds. With the gate the optional
// two never land within the guard of anything else.
TEST(flash_gate_spaces_the_three_writers) {
  FlashGate g;
  flashGateInit(g);
  const uint32_t guard = 5000;
  uint32_t ops[64];
  int n = 0;
  bool routeDue = true, logoDue = true;
  for (uint32_t now = 0; now < 120000; now += 10) {
    // the map writes 24 chunks, one per 100 ms, from t = 2 s; never waits
    if (now >= 2000 && now < 4400 && now % 100 == 0) { flashGateNote(g, now); ops[n++] = now; }
    if (routeDue && now >= 2500 && flashGateQuiet(g, now, guard)) {
      flashGateNote(g, now); ops[n++] = now; routeDue = false;
    }
    if (logoDue && now >= 3000 && flashGateQuiet(g, now, guard)) {
      flashGateNote(g, now); ops[n++] = now; logoDue = false;
    }
  }
  CHECK(!routeDue && !logoDue);           // both still happen
  CHECK_EQ(n, 26);
  // every non-map op is at least `guard` after the previous op of any kind
  for (int i = 24; i < n; i++) CHECK(ops[i] - ops[i - 1] >= guard);
}

// R3-C2: the loop takes `now` once at the top of a pass, and the map notes
// millis() later in the same pass. A note ahead of the caller's `now` is a
// write that has only just happened -- busy, not 49 days ago.
TEST(flash_gate_note_ahead_of_now_is_busy) {
  FlashGate g;
  flashGateInit(g);
  flashGateNote(g, 10003);
  CHECK(!flashGateQuiet(g, 10000, 5000));
  CHECK(!flashGateQuiet(g, 15002, 5000));
  CHECK(flashGateQuiet(g, 15003, 5000));
  // Across the millis() wrap as well.
  flashGateNote(g, 0x00000002u);
  CHECK(!flashGateQuiet(g, 0xFFFFFFF0u, 5000));
}

// A later note never moves the gate backwards: the route flush notes the
// pass's `now`, which can be earlier than a map note taken from millis().
TEST(flash_gate_earlier_note_does_not_rewind) {
  FlashGate g;
  flashGateInit(g);
  flashGateNote(g, 20050);     // map chunk, millis()
  flashGateNote(g, 20000);     // a writer noting the pass's earlier now
  CHECK(!flashGateQuiet(g, 25000, 5000));
  CHECK(flashGateQuiet(g, 25050, 5000));
}

// The loop's real sample order (AirRadar.ino): `now` at the top, the map
// notes millis() a few ms later, then the logo and route writers test `now`.
// No optional write may land while the map is writing, nor within the guard
// after its last chunk. Same shape as the reviewer's sim/r3_gate.
TEST(flash_gate_holds_in_the_loops_sample_order) {
  FlashGate g;
  flashGateInit(g);
  const uint32_t guard = 5000;
  uint32_t clock = 100000, lastMapNote = 0;
  int routeAt = -1;
  for (int pass = 0; pass < 200; pass++) {
    const uint32_t now = clock;                 // top of loop()
    clock += 3;                                 // web, feeder, enrich stages
    if (pass < 24) { flashGateNote(g, clock); lastMapNote = clock; }  // mapLoop chunk
    clock += 2;
    if (routeAt < 0 && flashGateQuiet(g, now, guard)) {               // route flush
      routeAt = pass;
      CHECK((int32_t)(now - lastMapNote) >= (int32_t)guard);   // signed: a later note is not "old"
      flashGateNote(g, now);
    }
    clock += 95;
  }
  CHECK(routeAt >= 24);                         // never inside the map write
}

// The signed test must not trade one wrap for another: a note more than
// 2^31 ms (24.8 days) old reads as "ahead" in int32, and must still be quiet,
// and a fresh note must still replace it. Only a note ahead by at most the
// guard is a same-pass write.
TEST(flash_gate_ancient_note_is_quiet_and_replaced) {
  FlashGate g;
  flashGateInit(g);
  flashGateNote(g, 0);
  CHECK(flashGateQuiet(g, 0x90000000u, 5000));          // ~28 days later
  CHECK(flashGateQuiet(g, 0xFFFFE000u, 5000));          // ~49.7 days less 8 s
  flashGateNote(g, 0x90000000u);
  CHECK(!flashGateQuiet(g, 0x90000000u + 100u, 5000));  // the new note counts
  CHECK(flashGateQuiet(g, 0x90000000u + 5000u, 5000));
}

// R3-C6: the map's write starts only on a quiet bus, and once open its chunks
// run back to back whatever the gate says.
TEST(flash_gate_map_write_starts_on_a_quiet_bus) {
  FlashGate g;
  flashGateInit(g);
  CHECK_EQ(flashGateWriteStep(g, false, 1000, 5000), FLASHW_OPEN);   // nothing yet
  flashGateNote(g, 10000);                                         // a logo save
  CHECK_EQ(flashGateWriteStep(g, false, 11000, 5000), FLASHW_WAIT);
  CHECK_EQ(flashGateWriteStep(g, false, 14999, 5000), FLASHW_WAIT);
  CHECK_EQ(flashGateWriteStep(g, false, 15000, 5000), FLASHW_OPEN);
  flashGateNote(g, 15000);                                         // the open
  CHECK_EQ(flashGateWriteStep(g, true, 15100, 5000), FLASHW_CHUNK);  // own chunks
  flashGateNote(g, 15100);
  CHECK_EQ(flashGateWriteStep(g, true, 15200, 5000), FLASHW_CHUNK);
  // A same-pass stamp ahead of now (R3-C2) holds the start too.
  CHECK_EQ(flashGateWriteStep(g, false, 15090, 5000), FLASHW_WAIT);
}

// All three writers honouring the gate, in the loop's pass order (map first,
// then logos, then the route flush): no two writes of different files land
// within the guard, and every writer still gets its turn.
TEST(flash_gate_all_three_writers_keep_clear) {
  FlashGate g;
  flashGateInit(g);
  const uint32_t guard = 5000;
  struct Op { uint32_t t; int who; };
  Op ops[64];
  int n = 0, chunksLeft = 24;
  bool mapOpen = false, mapQueued = false, logoDue = true, routeDue = true;
  uint32_t clock = 0;
  for (int pass = 0; pass < 2000; pass++) {
    const uint32_t now = clock;
    clock += 3;
    if (pass == 30) mapQueued = true;              // a stitch finishes
    if (mapQueued && chunksLeft > 0) {
      const FlashWriteStep st = flashGateWriteStep(g, mapOpen, clock, guard);
      if (st != FLASHW_WAIT) {
        mapOpen = true;
        chunksLeft--;
        flashGateNote(g, clock);
        ops[n++] = {clock, 0};
      }
    }
    if (logoDue && pass >= 10 && flashGateQuiet(g, now, guard)) {
      logoDue = false; flashGateNote(g, now); ops[n++] = {now, 1};
    }
    if (routeDue && pass >= 20 && flashGateQuiet(g, now, guard)) {
      routeDue = false; flashGateNote(g, now); ops[n++] = {now, 2};
    }
    clock += 97;
  }
  CHECK(!logoDue && !routeDue && chunksLeft == 0);
  CHECK_EQ(n, 26);
  for (int i = 1; i < n; i++)
    if (ops[i].who != 0 || ops[i - 1].who != 0)      // map chunk to map chunk is one write
      CHECK((int32_t)(ops[i].t - ops[i - 1].t) >= (int32_t)guard);
}
