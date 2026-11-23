// Host tests for logic/net_reap (rule 45): loop() deletes a network task only
// once it has parked AND eTaskGetState() says it is suspended, exactly once,
// and a task that never parks is reported, never deleted.
#include "minitest.h"
#include "logic/net_reap.h"

static NetReap fresh() {
  NetReap r;
  netReapInit(r);
  return r;
}

TEST(net_reap_kind_names_are_the_task_names) {
  CHECK_EQ(netKindName(NK_FEEDER), "feeder");
  CHECK_EQ(netKindName(NK_ROUTE), "route");
  CHECK_EQ(netKindName(NK_WX), "wx");
  CHECK_EQ(netKindName(NK_ISS), "iss");
  CHECK_EQ(netKindName(NK_LOGO), "logo");
  CHECK_EQ(netKindName(NK_MAP), "mapfetch");
  CHECK_EQ(netKindName(NK_COUNT), "?");
  CHECK_EQ(netKindName((NetKind)200), "?");
  CHECK_EQ((int)kNetOptionalMask, 0x3E);   // everything but the feeder
}

TEST(net_reap_an_unused_slot_does_nothing) {
  NetReap r = fresh();
  for (int k = 0; k < NK_COUNT; k++) {
    CHECK(netReapKindFree(r, (NetKind)k));
    CHECK_EQ((int)netReapStep(r, (NetKind)k, true, true, 1000), (int)NRA_NONE);
  }
  CHECK_EQ((int)netReapAliveMask(r), 0);
  CHECK_EQ(r.reapedTotal, 0u);
}

TEST(net_reap_needs_both_the_park_flag_and_suspended) {
  NetReap r = fresh();
  netReapStarted(r, NK_ROUTE, false, 100);
  CHECK(!netReapKindFree(r, NK_ROUTE));
  CHECK_EQ((int)netReapAliveMask(r), 1 << NK_ROUTE);
  // Still working: neither.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, 200), (int)NRA_NONE);
  // Flag set, not yet suspended: it is between the flag and vTaskSuspend, or
  // in the context switch itself (eTaskGetState said eRunning or eReady).
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, true, false, 300), (int)NRA_NONE);
  // Suspended by something else mid-work, flag not set: never ours to delete.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, true, 400), (int)NRA_NONE);
  CHECK(!netReapKindFree(r, NK_ROUTE));
  CHECK_EQ(r.reapedTotal, 0u);
  // Parked and suspended: reap, and the kind is free again.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, true, true, 500), (int)NRA_REAP);
  CHECK(netReapKindFree(r, NK_ROUTE));
  CHECK_EQ((int)netReapAliveMask(r), 0);
  CHECK_EQ(r.reapedTotal, 1u);
}

TEST(net_reap_reaps_each_task_once) {
  NetReap r = fresh();
  netReapStarted(r, NK_FEEDER, false, 0);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, 10), (int)NRA_REAP);
  // The device's flags may still read parked/suspended for the stale handle
  // on later passes: no second delete.
  for (uint32_t t = 11; t < 50; t++)
    CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, t), (int)NRA_NONE);
  CHECK_EQ(r.reapedTotal, 1u);
  // The next task of the kind is its own task: reaped once in turn.
  netReapStarted(r, NK_FEEDER, false, 2000);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, 2500), (int)NRA_REAP);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, 2501), (int)NRA_NONE);
  CHECK_EQ(r.reapedTotal, 2u);
}

TEST(net_reap_never_deletes_a_task_that_never_finishes) {
  NetReap r = fresh();
  netReapStarted(r, NK_MAP, false, 1000);
  // Running for ever: reported once, at AR_NET_TASK_STUCK_MS, never reaped.
  CHECK_EQ((int)netReapStep(r, NK_MAP, false, false, 1000 + AR_NET_TASK_STUCK_MS - 1),
           (int)NRA_NONE);
  CHECK_EQ((int)netReapStep(r, NK_MAP, false, false, 1000 + AR_NET_TASK_STUCK_MS),
           (int)NRA_STUCK);
  CHECK_EQ(r.stuckTotal, 1u);
  for (uint32_t i = 1; i < 100; i++)
    CHECK_EQ((int)netReapStep(r, NK_MAP, false, false, 1000 + AR_NET_TASK_STUCK_MS + i * 1000),
             (int)NRA_NONE);
  CHECK_EQ(r.stuckTotal, 1u);
  CHECK_EQ(r.reapedTotal, 0u);
  CHECK(!netReapKindFree(r, NK_MAP));      // its kind stays occupied
  // If it does park in the end, it is reaped like any other.
  CHECK_EQ((int)netReapStep(r, NK_MAP, true, true, 1000 + 2 * AR_NET_TASK_STUCK_MS),
           (int)NRA_REAP);
  CHECK(netReapKindFree(r, NK_MAP));
}

TEST(net_reap_a_task_parked_but_never_suspended_is_reported_not_reaped) {
  NetReap r = fresh();
  netReapStarted(r, NK_LOGO, false, 0);
  CHECK_EQ((int)netReapStep(r, NK_LOGO, true, false, AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  CHECK_EQ((int)netReapStep(r, NK_LOGO, true, false, AR_NET_TASK_STUCK_MS + 5), (int)NRA_NONE);
  CHECK_EQ(r.reapedTotal, 0u);
  CHECK_EQ(r.stuckTotal, 1u);
}

TEST(net_reap_stuck_report_survives_the_millis_wrap) {
  NetReap r = fresh();
  const uint32_t t0 = 0xFFFFF000u;
  netReapStarted(r, NK_ISS, false, t0);
  CHECK_EQ((int)netReapStep(r, NK_ISS, false, false, t0 + 0x2000u), (int)NRA_NONE);  // wrapped, 8 s
  CHECK_EQ((int)netReapStep(r, NK_ISS, false, false, t0 + (uint32_t)AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
}

TEST(net_reap_counts_the_internal_stack_fallback) {
  NetReap r = fresh();
  netReapStarted(r, NK_WX, true, 0);
  netReapStarted(r, NK_ISS, false, 0);
  CHECK_EQ(r.internalTotal, 1u);
  CHECK(r.slot[NK_WX].internalStack);
  CHECK(!r.slot[NK_ISS].internalStack);
  // An occupied kind is never started again: ignored, counted nowhere.
  netReapStarted(r, NK_WX, true, 5);
  CHECK_EQ(r.internalTotal, 1u);
  CHECK_EQ(r.slot[NK_WX].spawnMs, 0u);
  CHECK_EQ((int)netReapAliveMask(r), (1 << NK_WX) | (1 << NK_ISS));
}

TEST(net_reap_ignores_an_out_of_range_kind) {
  NetReap r = fresh();
  netReapStarted(r, NK_COUNT, true, 0);
  netReapStarted(r, (NetKind)77, false, 0);
  CHECK_EQ(r.internalTotal, 0u);
  CHECK(!netReapKindFree(r, NK_COUNT));    // never spawnable
  CHECK_EQ((int)netReapStep(r, NK_COUNT, true, true, 10), (int)NRA_NONE);
  CHECK_EQ((int)netReapAliveMask(r), 0);
}

// The property the device relies on, over many tasks: a model task runs,
// sets its park flag, may be preempted before it suspends, then suspends for
// good. The reaper is asked every pass with what eTaskGetState() would say,
// and must delete each task exactly once, and only while it is suspended.
namespace {
enum ModelState { M_RUNNING, M_FLAGGED, M_SUSPENDED, M_DELETED };
struct ModelTask { ModelState st; uint32_t parkAt, suspendAt; bool parkedFlag; };
uint32_t lcg(uint32_t& s) { s = s * 1664525u + 1013904223u; return s >> 8; }
}  // namespace

TEST(net_reap_model_never_deletes_a_running_task) {
  NetReap r = fresh();
  ModelTask m[NK_COUNT] = {};
  bool exists[NK_COUNT] = {};
  uint32_t seed = 12345, spawned = 0, deletedWrong = 0, reaps = 0;
  for (uint32_t now = 0; now < 2000000; now += 5) {          // a 5 ms loop pass
    for (int k = 0; k < NK_COUNT; k++) {
      ModelTask& t = m[k];
      if (exists[k]) {                                       // the task runs on core 0
        if (t.st == M_RUNNING && now >= t.parkAt) { t.st = M_FLAGGED; t.parkedFlag = true; }
        if (t.st == M_FLAGGED && now >= t.suspendAt) t.st = M_SUSPENDED;
      }
      const bool suspended = exists[k] && t.st == M_SUSPENDED;
      const bool parked = exists[k] && t.parkedFlag;
      const NetReapAct a = netReapStep(r, (NetKind)k, parked, suspended, now);
      if (a == NRA_REAP) {
        reaps++;
        if (!exists[k] || t.st != M_SUSPENDED) deletedWrong++;
        exists[k] = false;
        t.st = M_DELETED;
      }
      if (!exists[k] && netReapKindFree(r, (NetKind)k) && (lcg(seed) % 7) == 0) {
        netReapStarted(r, (NetKind)k, false, now);
        exists[k] = true;
        t.st = M_RUNNING;
        t.parkedFlag = false;
        t.parkAt = now + 5 + lcg(seed) % 3000;              // the fetch
        t.suspendAt = t.parkAt + (lcg(seed) % 4) * 5;        // preempted 0-3 passes
        spawned++;
      }
    }
  }
  CHECK(spawned > 1000);
  CHECK_EQ(deletedWrong, 0u);
  CHECK_EQ(reaps, r.reapedTotal);
  // Every task but the ones still alive at the end was reaped exactly once.
  uint32_t alive = 0;
  for (int k = 0; k < NK_COUNT; k++) alive += exists[k] ? 1u : 0u;
  CHECK_EQ(reaps + alive, spawned);
  CHECK_EQ(r.stuckTotal, 0u);
}
