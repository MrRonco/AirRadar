// Host tests for logic/flash_gate (R2-C8): the optional FATFS writers wait
// for a quiet bus instead of stacking their stalls on another writer's.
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
