// Host tests for logic/logo_slots (review round 1 of fix/no-runtime-writes:
// SEC-M1, SEC-L1, SEC-L3). Since v7.3.0 the RAM slots are the only logo
// tier, so a slot thrown away is a logo gone until the network is back.
#include <string.h>
#include "minitest.h"
#include "logic/logo_slots.h"

static const int      kN       = 24;          // net/logos.cpp kSlots
static const uint32_t kBad     = 60000;
static const uint32_t kBadCap  = 3600000;
static const uint32_t kGateMs  = 30000;       // net/logos.cpp kTlsShutRetryMs
static const uint32_t kSpawnMs = 5000;

// Scripted side effects; counts every question asked.
class FakePort : public LogoLaunchPort {
 public:
  bool gate = true, pix = true, spawnOk = true;
  int gateAsked = 0, pixAsked = 0, spawned = 0, lastSlot = -1;
  bool gateOpen() override { gateAsked++; return gate; }
  bool pixReady(int slot) override { pixAsked++; lastSlot = slot; return pix; }
  bool spawn(int slot) override { spawned++; lastSlot = slot; return spawnOk; }
};

static void fillOk(LogoEntry* e, int n, uint32_t base) {
  logoEntriesInit(e, n);
  for (int i = 0; i < n; i++) {
    e[i].key[0] = (char)('A' + i % 26);
    e[i].key[1] = (char)('A' + i / 26);
    e[i].key[2] = 'X';
    e[i].key[3] = 0;
    e[i].state = LOGO_OK;
    e[i].lastUse = base + (uint32_t)i * 1000;   // slot 0 the oldest
  }
}

// SEC-M1 in the reviewer's own scenario: the heap sits under the gate's
// floor, every slot holds a good logo, and new airlines keep arriving.
// Not one slot may change, however many times the launch is tried.
TEST(logo_launch_gate_shut_full_slots_changes_nothing) {
  LogoEntry e[kN], before[kN];
  fillOk(e, kN, 1000);
  memcpy(before, e, sizeof(e));
  FakePort port;
  port.gate = false;
  int slot = 99;
  for (int k = 0; k < 24; k++) {            // a new airline every 30 s for 12 min
    char key[4] = {'Q', (char)('A' + k), 'Z', 0};
    CHECK_EQ((int)logoLaunch(e, kN, key, 100000u + 30000u * k, port, kBad, kBadCap, &slot),
             (int)LOGOL_GATE_SHUT);
    CHECK_EQ(slot, -1);
  }
  CHECK(memcmp(before, e, sizeof(e)) == 0);
  for (int i = 0; i < kN; i++) CHECK_EQ((int)e[i].state, (int)LOGO_OK);
  CHECK_EQ(port.pixAsked, 0);               // asked before any slot is chosen
  CHECK_EQ(port.spawned, 0);
}

// Every other refusal leaves the table alone too: no pixel buffer, and a
// task that could not be created (the victim keeps its logo).
TEST(logo_launch_refusals_after_the_gate_change_nothing) {
  LogoEntry e[kN], before[kN];
  fillOk(e, kN, 1000);
  memcpy(before, e, sizeof(e));
  FakePort port;
  int slot = 99;
  port.pix = false;
  CHECK_EQ((int)logoLaunch(e, kN, "NEW", 50000, port, kBad, kBadCap, &slot), (int)LOGOL_NO_PIX);
  CHECK_EQ(slot, -1);
  CHECK_EQ(port.spawned, 0);
  CHECK(memcmp(before, e, sizeof(e)) == 0);
  port.pix = true;
  port.spawnOk = false;
  CHECK_EQ((int)logoLaunch(e, kN, "NEW", 50000, port, kBad, kBadCap, &slot),
           (int)LOGOL_SPAWN_FAILED);
  CHECK_EQ(slot, -1);
  CHECK_EQ(port.lastSlot, 0);               // it would have been the oldest
  CHECK(memcmp(before, e, sizeof(e)) == 0);
}

// A created task claims the slot: the key, PENDING, the touch, and a fresh
// backoff for a new airline -- and only then.
TEST(logo_launch_started_claims_the_oldest_slot) {
  LogoEntry e[kN];
  fillOk(e, kN, 1000);
  backoffFail(e[0].bad, 500);               // the evicted airline's history
  FakePort port;
  int slot = -1;
  CHECK_EQ((int)logoLaunch(e, kN, "NEW", 90000, port, kBad, kBadCap, &slot), (int)LOGOL_STARTED);
  CHECK_EQ(slot, 0);
  CHECK_EQ((const char*)e[0].key, "NEW");
  CHECK_EQ((int)e[0].state, (int)LOGO_PENDING);
  CHECK_EQ(e[0].lastUse, 90000u);
  CHECK(!e[0].bad.armed);
  CHECK_EQ(e[0].bad.baseMs, kBad);
  CHECK_EQ(e[0].bad.capMs, kBadCap);
  for (int i = 1; i < kN; i++) CHECK_EQ((int)e[i].state, (int)LOGO_OK);
  CHECK_EQ(port.gateAsked, 1);
  CHECK_EQ(port.spawned, 1);
}

// An UNKNOWN retry reuses its own slot and keeps its bad-body backoff, so a
// broken file stays backed off; a free slot is taken before any eviction.
TEST(logo_launch_retry_reuses_its_slot_and_free_slots_go_first) {
  LogoEntry e[4];
  logoEntriesInit(e, 4);
  strcpy(e[0].key, "AAA"); e[0].state = LOGO_OK;      e[0].lastUse = 10;
  strcpy(e[2].key, "BBB"); e[2].state = LOGO_UNKNOWN; e[2].lastUse = 20;
  backoffFail(e[2].bad, 20);
  FakePort port;
  int slot = -1;
  CHECK_EQ((int)logoLaunch(e, 4, "BBB", 99999, port, kBad, kBadCap, &slot), (int)LOGOL_STARTED);
  CHECK_EQ(slot, 2);
  CHECK(e[2].bad.armed);                    // same airline: history kept
  CHECK_EQ(logoSlotFor(e, 4, "CCC", 100000), 1);      // the first free slot
  CHECK_EQ(logoFind(e, 4, "AAA"), 0);
  CHECK_EQ(logoFind(e, 4, "ZZZ"), -1);
  CHECK_EQ(logoFind(e, 4, ""), -1);
  CHECK_EQ(logoFind(e, 4, nullptr), -1);
}

// SEC-L3: the LRU victim is the slot used longest ago, across the wrap.
// With raw `lastUse <` the slot touched just after the wrap (a small
// number) looked the oldest and was evicted ahead of one 30 s older.
TEST(logo_slot_lru_survives_the_millis_wrap) {
  LogoEntry e[3];
  fillOk(e, 3, 0);
  e[0].lastUse = 0xFFFFFFFFu - 40000u;      // 40 s before the wrap: the oldest
  e[1].lastUse = 0xFFFFFFFFu - 10000u;      // 10 s before
  e[2].lastUse = 5000u;                     // just after it
  const uint32_t now = 20000u;
  CHECK_EQ(logoSlotFor(e, 3, "NEW", now), 0);
  CHECK_EQ(logoAge(now, e[2].lastUse), 15000u);
  CHECK_EQ(logoAge(now, e[0].lastUse), 60001u);
  // A touch stamped a few ms AHEAD of `now` (millis() later in the pass)
  // is the newest, not 49.7 days old.
  e[1].lastUse = now + 3;
  CHECK_EQ(logoAge(now, e[1].lastUse), 0u);
  e[0].lastUse = now - 100;
  e[2].lastUse = now - 50;
  CHECK_EQ(logoSlotFor(e, 3, "NEW", now), 0);
}

// SEC-L1: every refusal has a cooldown, so the selected aircraft's own tick
// cannot retry a failed spawn at UI rate.
TEST(logo_launch_retry_delays) {
  CHECK_EQ(logoLaunchRetryMs(LOGOL_GATE_SHUT, kGateMs, kSpawnMs), kGateMs);
  CHECK_EQ(logoLaunchRetryMs(LOGOL_SPAWN_FAILED, kGateMs, kSpawnMs), kSpawnMs);
  CHECK(logoLaunchRetryMs(LOGOL_NO_PIX, kGateMs, kSpawnMs) > 0);
  CHECK_EQ(logoLaunchRetryMs(LOGOL_STARTED, kGateMs, kSpawnMs), 0u);
}

TEST(logo_slots_empty_table_is_inert) {
  LogoEntry e[1];
  logoEntriesInit(e, 1);
  CHECK_EQ(logoSlotFor(e, 0, "AAA", 0), -1);
  FakePort port;
  int slot = 7;
  CHECK_EQ((int)logoLaunch(e, 0, "AAA", 0, port, kBad, kBadCap, &slot), (int)LOGOL_NO_PIX);
  CHECK_EQ(slot, -1);
  CHECK_EQ(port.spawned, 0);
}
