// Host tests for logic/net_cap (rule 45): the feeder plus at most one other
// network task, the feeder never deferred, a deferral counted once per
// spawn, and the optional slot handed out oldest want first, so no kind can
// starve another.
#include "minitest.h"
#include "logic/net_cap.h"

static NetCap freshCap() {
  NetCap c;
  netCapInit(c);
  return c;
}
static uint8_t bit(NetKind k) { return (uint8_t)(1u << k); }

TEST(net_cap_the_feeder_is_never_deferred) {
  NetCap c = freshCap();
  const uint8_t masks[] = {0, bit(NK_ROUTE), bit(NK_MAP), (uint8_t)(bit(NK_ROUTE) | bit(NK_ISS))};
  for (uint8_t m : masks) CHECK_EQ((int)netCapAsk(c, NK_FEEDER, m, 100), (int)NCAP_GRANT);
  // Even behind a queue of older optional wants.
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, bit(NK_LOGO), 200), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_FEEDER, bit(NK_LOGO), 300), (int)NCAP_GRANT);
  CHECK_EQ(c.deferredTotal, 1u);
}

TEST(net_cap_a_kind_whose_task_still_exists_is_busy_not_deferred) {
  NetCap c = freshCap();
  CHECK_EQ((int)netCapAsk(c, NK_FEEDER, bit(NK_FEEDER), 10), (int)NCAP_KIND_BUSY);
  CHECK_EQ((int)netCapAsk(c, NK_ISS, bit(NK_ISS), 10), (int)NCAP_KIND_BUSY);
  CHECK_EQ(c.deferredTotal, 0u);
  CHECK(!c.wanting[NK_ISS]);
  CHECK_EQ((int)netCapAsk(c, NK_COUNT, 0, 10), (int)NCAP_KIND_BUSY);   // never spawnable
  CHECK_EQ((int)netCapAsk(c, (NetKind)99, 0, 10), (int)NCAP_KIND_BUSY);
}

TEST(net_cap_one_optional_task_at_a_time) {
  NetCap c = freshCap();
  CHECK_EQ(AR_NET_OPTIONAL_MAX, 1);
  for (int a = 1; a < NK_COUNT; a++)
    for (int k = 1; k < NK_COUNT; k++) {
      if (a == k) continue;
      NetCap d = freshCap();
      CHECK_EQ((int)netCapAsk(d, (NetKind)k, bit((NetKind)a), 0), (int)NCAP_DEFER);
      // The feeder alive as well changes nothing for an optional kind.
      CHECK_EQ((int)netCapAsk(d, (NetKind)k, (uint8_t)(bit((NetKind)a) | bit(NK_FEEDER)), 1),
               (int)NCAP_DEFER);
    }
  // Only the feeder alive: an optional kind may run beside it.
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, bit(NK_FEEDER), 0), (int)NCAP_GRANT);
}

TEST(net_cap_counts_one_deferral_per_spawn_not_per_ask) {
  NetCap c = freshCap();
  for (uint32_t t = 0; t < 10000; t += 5)                     // asks every 5 ms pass
    CHECK_EQ((int)netCapAsk(c, NK_WX, bit(NK_MAP), t), (int)NCAP_DEFER);
  CHECK_EQ(c.deferredTotal, 1u);
  CHECK_EQ((int)netCapAsk(c, NK_WX, 0, 10000), (int)NCAP_GRANT);
  CHECK(!c.wanting[NK_WX]);
  // The next spawn of the kind is deferred again: a second count.
  CHECK_EQ((int)netCapAsk(c, NK_WX, bit(NK_MAP), 20000), (int)NCAP_DEFER);
  CHECK_EQ(c.deferredTotal, 2u);
}

TEST(net_cap_the_oldest_want_wins_whoever_asks_first) {
  NetCap c = freshCap();
  const uint8_t logo = bit(NK_LOGO);
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, logo, 10), (int)NCAP_DEFER);   // route queued first
  CHECK_EQ((int)netCapAsk(c, NK_ISS, logo, 20), (int)NCAP_DEFER);     // then iss
  // The logo task is reaped. iss asks first in the pass but route is older.
  CHECK_EQ((int)netCapAsk(c, NK_ISS, 0, 30), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_WX, 0, 30), (int)NCAP_DEFER);         // a newcomer queues too
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, 0, 30), (int)NCAP_GRANT);
  // Route runs. When it is gone, iss is next, then wx.
  CHECK_EQ((int)netCapAsk(c, NK_WX, bit(NK_ROUTE), 40), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_WX, 0, 50), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_ISS, 0, 50), (int)NCAP_GRANT);
  CHECK_EQ((int)netCapAsk(c, NK_WX, bit(NK_ISS), 60), (int)NCAP_DEFER);   // iss runs
  CHECK_EQ((int)netCapAsk(c, NK_WX, 0, 70), (int)NCAP_GRANT);            // and is reaped
  CHECK_EQ(c.deferredTotal, 3u);                                       // route, iss, wx
}

TEST(net_cap_a_want_that_stops_asking_loses_its_place) {
  NetCap c = freshCap();
  CHECK_EQ((int)netCapAsk(c, NK_MAP, bit(NK_ROUTE), 1000), (int)NCAP_DEFER);
  // The map never asks again (its fetch was cancelled). Within the TTL it
  // still holds the slot for itself...
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, 0, 1000 + AR_NET_WANT_TTL_MS), (int)NCAP_DEFER);
  // ...past it, the next asker gets the slot.
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, 0, 1001 + AR_NET_WANT_TTL_MS), (int)NCAP_GRANT);
  // If the map comes back later it is a new want, and a new deferral.
  CHECK_EQ((int)netCapAsk(c, NK_MAP, bit(NK_LOGO), 9000), (int)NCAP_DEFER);
  CHECK_EQ(c.deferredTotal, 3u);                                       // map, logo, map
}

TEST(net_cap_asking_keeps_the_place_beyond_the_ttl) {
  NetCap c = freshCap();
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, bit(NK_MAP), 0), (int)NCAP_DEFER);
  for (uint32_t t = AR_NET_DEFER_RETRY_MS; t <= 60000; t += AR_NET_DEFER_RETRY_MS)
    CHECK_EQ((int)netCapAsk(c, NK_ROUTE, bit(NK_MAP), t), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_ISS, bit(NK_MAP), 60001), (int)NCAP_DEFER);   // younger
  // The map is gone; iss asks first and still waits behind route's minute.
  CHECK_EQ((int)netCapAsk(c, NK_ISS, 0, 60002), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, 0, 60002 + AR_NET_DEFER_RETRY_MS), (int)NCAP_GRANT);
  CHECK_EQ(c.deferredTotal, 2u);
  static_assert(AR_NET_WANT_TTL_MS >= 4 * AR_NET_DEFER_RETRY_MS,
                "a retrying kind must renew its want well inside the TTL");
}

TEST(net_cap_ties_go_to_the_lower_kind) {
  NetCap c = freshCap();
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, bit(NK_MAP), 500), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, bit(NK_MAP), 500), (int)NCAP_DEFER);   // same ms
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, 0, 505), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, 0, 505), (int)NCAP_GRANT);
}

TEST(net_cap_queue_order_survives_the_millis_wrap) {
  NetCap c = freshCap();
  const uint32_t t0 = 0xFFFFFF00u;
  CHECK_EQ((int)netCapAsk(c, NK_MAP, bit(NK_WX), t0), (int)NCAP_DEFER);          // older
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, bit(NK_WX), t0 + 0x200u), (int)NCAP_DEFER); // wrapped
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, 0, t0 + 0x300u), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_MAP, 0, t0 + 0x300u), (int)NCAP_GRANT);
}

// Code review round 1, M1: loop() and a tap handler stamp their asks from
// different millis() reads, so a want can be stamped LATER than the ask that
// checks it. That want is fresh, not 4 billion ms old: it must keep its place
// and its single count.
TEST(net_cap_a_want_stamped_after_the_asker_is_not_expired) {
  NetCap c = freshCap();
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, bit(NK_ROUTE), 1000), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_MAP, bit(NK_ROUTE), 1010), (int)NCAP_DEFER);
  CHECK_EQ(c.deferredTotal, 2u);
  // The slot frees. The map asks first with a fresh millis() (still behind
  // the older logo want), then the logo with loop()'s earlier `now`.
  CHECK_EQ((int)netCapAsk(c, NK_MAP, 0, 1120), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, 0, 1100), (int)NCAP_GRANT);
  CHECK(c.wanting[NK_MAP]);                       // still queued
  CHECK_EQ(c.wantSinceMs[NK_MAP], 1010u);         // in its old place
  // The logo runs: the map waits on the same want, not a second one.
  CHECK_EQ((int)netCapAsk(c, NK_MAP, bit(NK_LOGO), 1130), (int)NCAP_DEFER);
  CHECK_EQ(c.deferredTotal, 2u);
  // A newer kind still queues behind it.
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, 0, 1140), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_MAP, 0, 1150), (int)NCAP_GRANT);
}

// Security M3 / code M2: a task past its kind's stuck threshold (relief,
// logic/net_reap) no longer holds the optional slot, but its own kind stays
// busy: one stuck task blocks only its own kind again.
TEST(net_cap_a_relieved_stuck_task_does_not_hold_the_slot) {
  NetCap c = freshCap();
  const uint8_t alive = bit(NK_ISS);
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, alive, 100, 0), (int)NCAP_DEFER);
  CHECK_EQ((int)netCapAsk(c, NK_ROUTE, alive, 200, bit(NK_ISS)), (int)NCAP_GRANT);
  CHECK_EQ((int)netCapAsk(c, NK_ISS, alive, 300, bit(NK_ISS)), (int)NCAP_KIND_BUSY);
  // Relief covers only the relieved kind: another live one still counts.
  CHECK_EQ((int)netCapAsk(c, NK_WX, (uint8_t)(alive | bit(NK_LOGO)), 400, bit(NK_ISS)),
           (int)NCAP_DEFER);
  // A relief bit for a kind that is not alive changes nothing.
  CHECK_EQ((int)netCapAsk(c, NK_LOGO, bit(NK_MAP), 500, bit(NK_ROUTE)), (int)NCAP_DEFER);
}

// ---- A loop() model: five optional kinds, asked in loop order ----
// Each kind becomes due on its own cadence after its last spawn and then
// asks every pass (wx, iss, logo stay due) or every AR_NET_DEFER_RETRY_MS
// (route, map arm a short retry). A granted kind spawns at once; its task
// runs `dur` ms, and is reaped on the next pass.
namespace {
struct KindModel {
  NetKind  k;
  uint32_t periodMs;     // due this long after its last spawn
  uint32_t durMs;        // how long its task lives
  bool     retryTimer;   // asks every AR_NET_DEFER_RETRY_MS instead of every pass
  // state
  bool     alive;
  uint32_t lastSpawn, endsAt, nextAsk, dueSince;
  bool     due;
  uint32_t grants, maxWait;
};
struct Sim { uint32_t grants[NK_COUNT]; uint32_t maxWait[NK_COUNT]; };

Sim runModel(KindModel* m, int n, uint32_t spanMs) {
  NetCap c;
  netCapInit(c);
  for (int i = 0; i < n; i++) {
    m[i].alive = false;
    m[i].lastSpawn = 0;
    m[i].due = true;
    m[i].dueSince = 0;
    m[i].nextAsk = 0;
    m[i].grants = 0;
    m[i].maxWait = 0;
  }
  for (uint32_t now = 0; now < spanMs; now += 5) {
    // Reap: a task that ended before this pass is gone.
    for (int i = 0; i < n; i++)
      if (m[i].alive && now >= m[i].endsAt + 5) m[i].alive = false;
    for (int i = 0; i < n; i++) {                     // loop() order
      KindModel& km = m[i];
      if (!km.alive && !km.due && now - km.lastSpawn >= km.periodMs) {
        km.due = true;
        km.dueSince = now;
        km.nextAsk = now;
      }
      if (!km.due || km.alive || now < km.nextAsk) continue;
      uint8_t alive = 0;
      for (int j = 0; j < n; j++) if (m[j].alive) alive |= (uint8_t)(1u << m[j].k);
      const NetCapVerdict v = netCapAsk(c, km.k, alive, now);
      if (v == NCAP_GRANT) {
        const uint32_t wait = now - km.dueSince;
        if (wait > km.maxWait) km.maxWait = wait;
        km.grants++;
        km.alive = true;
        km.due = false;
        km.lastSpawn = now;
        km.endsAt = now + km.durMs;
      } else if (km.retryTimer) {
        km.nextAsk = now + AR_NET_DEFER_RETRY_MS;
      }
    }
  }
  Sim s = {};
  for (int i = 0; i < n; i++) { s.grants[m[i].k] = m[i].grants; s.maxWait[m[i].k] = m[i].maxWait; }
  return s;
}
}  // namespace

// The brief's case: ISS every 15 s must not starve routes. Here an ISS task
// outlives its own period (a slow open-notify), so ISS is due again the
// moment its task ends, and loop() asks it before the route walk. First
// asker wins would never run another route.
TEST(net_cap_iss_cannot_starve_routes) {
  KindModel m[] = {
    {NK_ISS,   15000, 15500, false, false, 0, 0, 0, 0, false, 0, 0},
    {NK_ROUTE,  9000,  1500, true,  false, 0, 0, 0, 0, false, 0, 0},
  };
  const Sim s = runModel(m, 2, 10 * 60 * 1000);
  CHECK(s.grants[NK_ROUTE] >= 20);                 // about one per ISS task
  CHECK(s.maxWait[NK_ROUTE] <= 15500 + 2 * AR_NET_DEFER_RETRY_MS + 10);
  CHECK(s.grants[NK_ISS] >= 20);
  CHECK(s.maxWait[NK_ISS] <= 1500 + AR_NET_DEFER_RETRY_MS + 20);
}

// Every optional kind busy and always due again: each waits at most one
// task of each other kind (whoever was queued before it), never longer.
TEST(net_cap_every_kind_gets_its_turn) {
  KindModel m[] = {
    {NK_WX,    0,  900, false, false, 0, 0, 0, 0, false, 0, 0},
    {NK_ISS,   0,  400, false, false, 0, 0, 0, 0, false, 0, 0},
    {NK_MAP,   0, 9000, true,  false, 0, 0, 0, 0, false, 0, 0},
    {NK_LOGO,  0, 1200, false, false, 0, 0, 0, 0, false, 0, 0},
    {NK_ROUTE, 0, 1500, true,  false, 0, 0, 0, 0, false, 0, 0},
  };
  const Sim s = runModel(m, 5, 30 * 60 * 1000);
  uint32_t sumDur = 0;
  for (const KindModel& km : m) sumDur += km.durMs;
  for (const KindModel& km : m) {
    CHECK(s.grants[km.k] >= 100);
    // Others' tasks, each reaped a pass later, plus a retry timer's lag.
    const uint32_t bound = (sumDur - km.durMs) + 5 * 10 + AR_NET_DEFER_RETRY_MS;
    if (s.maxWait[km.k] > bound)
      minitest::fail(__FILE__, __LINE__, std::string(netKindName(km.k)) + " waited " +
                     std::to_string(s.maxWait[km.k]) + " ms, bound " + std::to_string(bound));
  }
  // Round robin in effect: the grants differ by at most one between kinds.
  uint32_t lo = 0xFFFFFFFFu, hi = 0;
  for (const KindModel& km : m) {
    if (s.grants[km.k] < lo) lo = s.grants[km.k];
    if (s.grants[km.k] > hi) hi = s.grants[km.k];
  }
  CHECK(hi - lo <= 1);
}
