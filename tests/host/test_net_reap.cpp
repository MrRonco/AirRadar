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
  netReapStarted(r, NK_ROUTE, 100);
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
  netReapStarted(r, NK_FEEDER, 0);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, 10), (int)NRA_REAP);
  // The device's flags may still read parked/suspended for the stale handle
  // on later passes: no second delete.
  for (uint32_t t = 11; t < 50; t++)
    CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, t), (int)NRA_NONE);
  CHECK_EQ(r.reapedTotal, 1u);
  // The next task of the kind is its own task: reaped once in turn.
  netReapStarted(r, NK_FEEDER, 2000);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, 2500), (int)NRA_REAP);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, 2501), (int)NRA_NONE);
  CHECK_EQ(r.reapedTotal, 2u);
}

TEST(net_reap_never_deletes_a_task_that_never_finishes) {
  NetReap r = fresh();
  netReapStarted(r, NK_ROUTE, 1000);
  // Running for ever: reported once, at AR_NET_TASK_STUCK_MS, never reaped.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, 1000 + AR_NET_TASK_STUCK_MS - 1),
           (int)NRA_NONE);
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, 1000 + AR_NET_TASK_STUCK_MS),
           (int)NRA_STUCK);
  CHECK_EQ(r.stuckTotal, 1u);
  for (uint32_t i = 1; i < 100; i++)
    CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, 1000 + AR_NET_TASK_STUCK_MS + i * 1000),
             (int)NRA_NONE);
  CHECK_EQ(r.stuckTotal, 1u);
  CHECK_EQ(r.reapedTotal, 0u);
  CHECK(!netReapKindFree(r, NK_ROUTE));      // its kind stays occupied
  // If it does park in the end, it is reaped like any other.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, true, true, 1000 + 2 * AR_NET_TASK_STUCK_MS),
           (int)NRA_REAP);
  CHECK(netReapKindFree(r, NK_ROUTE));
}

TEST(net_reap_a_task_parked_but_never_suspended_is_reported_not_reaped) {
  NetReap r = fresh();
  netReapStarted(r, NK_LOGO, 0);
  CHECK_EQ((int)netReapStep(r, NK_LOGO, true, false, AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  CHECK_EQ((int)netReapStep(r, NK_LOGO, true, false, AR_NET_TASK_STUCK_MS + 5), (int)NRA_NONE);
  CHECK_EQ(r.reapedTotal, 0u);
  CHECK_EQ(r.stuckTotal, 1u);
}

TEST(net_reap_stuck_report_survives_the_millis_wrap) {
  NetReap r = fresh();
  const uint32_t t0 = 0xFFFFF000u;
  netReapStarted(r, NK_ISS, t0);
  CHECK_EQ((int)netReapStep(r, NK_ISS, false, false, t0 + 0x2000u), (int)NRA_NONE);  // wrapped, 8 s
  CHECK_EQ((int)netReapStep(r, NK_ISS, false, false, t0 + (uint32_t)AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
}

// Code review round 1, M2: a healthy but slow mosaic can outlive the
// generic threshold, so the map has its own, above its whole-mosaic deadline
// plus one tile's worst case; every other kind keeps AR_NET_TASK_STUCK_MS.
TEST(net_reap_the_map_has_its_own_stuck_threshold) {
  CHECK_EQ(netReapStuckMs(NK_MAP), (uint32_t)AR_NET_MAP_STUCK_MS);
  CHECK(AR_NET_MAP_STUCK_MS >= AR_MAP_MOSAIC_MS + AR_MAP_TILE_WORST_MS);
  CHECK(AR_MAP_TILE_WORST_MS >= AR_MAP_TLS_REACQUIRE_MS + AR_HTTP_CONNECT_MS +
                                AR_TLS_HANDSHAKE_S * 1000UL + AR_FETCH_HEAD_MS + AR_TILE_BODY_MS);
  for (int k = 0; k < NK_COUNT; k++)
    if (k != NK_MAP) CHECK_EQ(netReapStuckMs((NetKind)k), (uint32_t)AR_NET_TASK_STUCK_MS);
  NetReap r = fresh();
  netReapStarted(r, NK_MAP, 0);
  CHECK_EQ((int)netReapStep(r, NK_MAP, false, false, AR_NET_TASK_STUCK_MS), (int)NRA_NONE);
  CHECK_EQ((int)netReapStep(r, NK_MAP, false, false, AR_NET_MAP_STUCK_MS - 1), (int)NRA_NONE);
  CHECK_EQ((int)netReapStep(r, NK_MAP, false, false, AR_NET_MAP_STUCK_MS), (int)NRA_STUCK);
}

// Security M3 / code M2: what a stuck task does to the slot. Once reported it
// stops counting against AR_NET_OPTIONAL_MAX (relief), at most
// AR_NET_STUCK_RELIEF_MAX of them, and it is still never deleted unparked.
TEST(net_reap_a_reported_stuck_task_is_relieved_not_deleted) {
  NetReap r = fresh();
  netReapStarted(r, NK_ISS, 0);
  CHECK_EQ((int)netReapStuckMask(r), 0);
  CHECK_EQ((int)netReapReliefMask(r), 0);
  CHECK_EQ((int)netReapStep(r, NK_ISS, false, false, AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  CHECK_EQ((int)netReapStuckMask(r), 1 << NK_ISS);
  CHECK_EQ((int)netReapReliefMask(r), 1 << NK_ISS);
  CHECK(!netReapKindFree(r, NK_ISS));
  CHECK_EQ(r.reapedTotal, 0u);
  // A second stuck kind is reported but not relieved: the worst case stays
  // the feeder, one live optional task and AR_NET_STUCK_RELIEF_MAX stuck one.
  CHECK_EQ(AR_NET_STUCK_RELIEF_MAX, 1);
  netReapStarted(r, NK_LOGO, 1000);
  CHECK_EQ((int)netReapStep(r, NK_LOGO, false, false, 1000 + AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  CHECK_EQ((int)netReapStuckMask(r), (1 << NK_ISS) | (1 << NK_LOGO));
  CHECK_EQ((int)netReapReliefMask(r), 1 << NK_ISS);
  // The relieved one parks at last: reaped, and the relief passes on.
  CHECK_EQ((int)netReapStep(r, NK_ISS, true, true, 2 * AR_NET_TASK_STUCK_MS), (int)NRA_REAP);
  CHECK_EQ((int)netReapStuckMask(r), 1 << NK_LOGO);
  CHECK_EQ((int)netReapReliefMask(r), 1 << NK_LOGO);
  // A stuck feeder is reported but never needs relief: it is not capped.
  netReapStarted(r, NK_FEEDER, 0);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, false, false, AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  CHECK_EQ((int)netReapReliefMask(r), 1 << NK_LOGO);
}

// Code review round 1, M4: netSpawn() enforces the cap itself, not only the
// callers' netSpawnAllowed(): a second optional task is refused while one
// counts, and the feeder always may.
TEST(net_reap_may_spawn_enforces_the_cap) {
  NetReap r = fresh();
  CHECK(netReapMaySpawn(r, NK_FEEDER));
  CHECK(netReapMaySpawn(r, NK_ROUTE));
  netReapStarted(r, NK_ROUTE, 0);
  CHECK(!netReapMaySpawn(r, NK_ROUTE));            // its kind is occupied
  for (int k = NK_WX; k < NK_COUNT; k++) CHECK(!netReapMaySpawn(r, (NetKind)k));
  CHECK(netReapMaySpawn(r, NK_FEEDER));
  netReapStarted(r, NK_FEEDER, 0);
  CHECK(!netReapMaySpawn(r, NK_FEEDER));
  // The route is reported stuck: one more optional kind may run beside it.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  CHECK(netReapMaySpawn(r, NK_WX));
  netReapStarted(r, NK_WX, AR_NET_TASK_STUCK_MS);
  CHECK(!netReapMaySpawn(r, NK_ISS));
  CHECK(!netReapMaySpawn(r, NK_COUNT));
  CHECK(!netReapMaySpawn(r, (NetKind)99));
}

// Code review round 2, N1: a tap-selected route spawns inside
// lv_timer_handler(), after loop() took `now`, so its spawn stamp is LATER
// than the `now` the reaper is handed. That is a task 0 ms old, not one
// 49 days old: not stuck, not relieved, not counted.
TEST(net_reap_a_spawn_stamped_after_now_is_not_stuck) {
  NetReap r = fresh();
  netReapStarted(r, NK_ROUTE, 10000);
  for (uint32_t back = 1; back <= 2000; back += 7)
    CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, 10000 - back), (int)NRA_NONE);
  CHECK_EQ(r.stuckTotal, 0u);
  CHECK_EQ((int)netReapStuckMask(r), 0);
  CHECK_EQ((int)netReapReliefMask(r), 0);
  CHECK(!netReapMaySpawn(r, NK_ISS));           // still holds the optional slot
  // Across the wrap as well.
  NetReap w = fresh();
  netReapStarted(w, NK_LOGO, 0x00000010u);
  CHECK_EQ((int)netReapStep(w, NK_LOGO, false, false, 0xFFFFFFF0u), (int)NRA_NONE);
  CHECK_EQ(w.stuckTotal, 0u);
  // It is still reported once it really is old.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, 10000 + AR_NET_TASK_STUCK_MS),
           (int)NRA_STUCK);
}

// RC10: airradar_net_tasks_started_total replaces RC9's fallback counter
// (there is no fallback: every stack is internal). It counts each task once,
// at its start, so started = reaped + alive at every read.
TEST(net_reap_counts_every_start_once) {
  NetReap r = fresh();
  CHECK_EQ(r.startedTotal, 0u);
  netReapStarted(r, NK_WX, 0);
  netReapStarted(r, NK_ISS, 0);
  CHECK_EQ(r.startedTotal, 2u);
  // An occupied kind is never started again: ignored, counted nowhere.
  netReapStarted(r, NK_WX, 5);
  CHECK_EQ(r.startedTotal, 2u);
  CHECK_EQ(r.slot[NK_WX].spawnMs, 0u);
  CHECK_EQ((int)netReapAliveMask(r), (1 << NK_WX) | (1 << NK_ISS));
  // Reaped and started again: a second start.
  CHECK_EQ((int)netReapStep(r, NK_WX, true, true, 10), (int)NRA_REAP);
  netReapStarted(r, NK_WX, 20);
  CHECK_EQ(r.startedTotal, 3u);
  CHECK_EQ(r.reapedTotal, 1u);
}

TEST(net_reap_ignores_an_out_of_range_kind) {
  NetReap r = fresh();
  netReapStarted(r, NK_COUNT, 0);
  netReapStarted(r, (NetKind)77, 0);
  CHECK_EQ(r.startedTotal, 0u);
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
        netReapStarted(r, (NetKind)k, now);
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
  CHECK_EQ(r.startedTotal, spawned);
  CHECK_EQ(r.startedTotal, r.reapedTotal + alive);
  CHECK_EQ(netReapAliveCount(r), alive);
  CHECK_EQ(r.stuckTotal, 0u);
}

// Security review round 1, L-4: a refused create is counted, once, and
// leaves the kind free and nothing started.
TEST(net_reap_counts_a_refused_create) {
  NetReap r = fresh();
  CHECK_EQ(r.createFailedTotal, 0u);
  netReapCreateFailed(r, NK_ROUTE);
  netReapCreateFailed(r, NK_FEEDER);
  CHECK_EQ(r.createFailedTotal, 2u);
  CHECK_EQ(r.startedTotal, 0u);
  CHECK(netReapKindFree(r, NK_ROUTE));
  CHECK(netReapMaySpawn(r, NK_ROUTE));
  // An out-of-range kind is still a refused create the device made.
  netReapCreateFailed(r, NK_COUNT);
  CHECK_EQ(r.createFailedTotal, 3u);
}

// Code review round 1, L2: the alive gauge makes started = reaped + alive
// checkable exactly from /metrics, through a stuck task and a reap.
TEST(net_reap_alive_count_closes_the_started_reaped_sum) {
  NetReap r = fresh();
  CHECK_EQ(netReapAliveCount(r), 0u);
  netReapStarted(r, NK_ROUTE, 0);
  CHECK_EQ(netReapAliveCount(r), 1u);
  // The route sticks and is relieved; the feeder and the ISS start beside
  // it: three alive.
  CHECK_EQ((int)netReapStep(r, NK_ROUTE, false, false, AR_NET_TASK_STUCK_MS), (int)NRA_STUCK);
  netReapStarted(r, NK_FEEDER, AR_NET_TASK_STUCK_MS);
  CHECK_EQ(netReapAliveCount(r), 2u);
  netReapStarted(r, NK_ISS, AR_NET_TASK_STUCK_MS);
  CHECK_EQ(netReapAliveCount(r), 3u);
  CHECK_EQ(r.startedTotal, r.reapedTotal + netReapAliveCount(r));
  // A parked one is alive until it is reaped.
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, false, AR_NET_TASK_STUCK_MS), (int)NRA_NONE);
  CHECK_EQ(netReapAliveCount(r), 3u);
  CHECK_EQ((int)netReapStep(r, NK_FEEDER, true, true, AR_NET_TASK_STUCK_MS), (int)NRA_REAP);
  CHECK_EQ(netReapAliveCount(r), 2u);
  CHECK_EQ(r.startedTotal, r.reapedTotal + netReapAliveCount(r));
}
