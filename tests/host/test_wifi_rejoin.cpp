// Host tests for logic/wifi_rejoin (rule 43) and wifiFlowOwnsStation().
// The owner's report (RC6, HIL 28 B): after a router restart the panel stayed
// offline, clock ticking, until the stored network was re-selected by hand.
#include "minitest.h"
#include "logic/wifi_rejoin.h"
#include "logic/wifi_flow.h"
#include "config.h"
#include <stdint.h>

namespace {

// The esp32 core 3.3.10 station and an access point that restarts, as far as
// the rejoin depends on them. Times in ms.
//  - A disconnect for a reason `_is_staReconnectableReason()` lists
//    (STA.cpp:66-92: NO_AP_FOUND, BEACON_TIMEOUT, ...) starts the next
//    attempt at once, while auto-reconnect is on (STA.cpp:164).
//  - AUTH_FAIL (202) is not on that list. After the very first disconnect
//    since boot (`first_connect`, STA.cpp:160-162, retried once for any reason),
//    it ends the core's reconnection for good: the station sits idle.
//  - An AP mid-boot beacons before its authenticator answers (`authAt` after
//    `upAt`): an attempt in that window fails AUTH_FAIL. This is the brief's
//    probable cause, modelled; it is not measured.
//  - A link lost to a dead AP is noticed after a beacon timeout.
//  - Round 2 (both reviews' MEDIUM-1): an association made before the AP's
//    DHCP server answers (`dhcpAt`) can stay associated with no address
//    for good -- the stalled-lease shape. `reconnect()` (STA.cpp:572-577:
//    esp_wifi_disconnect, then esp_wifi_connect, no config write) drops the
//    association and starts a fresh one; `begin()` on an associated station
//    would erase the core's config first (STA.cpp:381), so the model counts
//    it as a violation.
struct FakeNet {
  // the access point
  uint32_t downAt = UINT32_MAX, upAt = 0, authAt = 0, dhcpAt = 0;
  // the station
  enum St { IDLE, TRYING, ASSOC, UP } st = IDLE;
  uint32_t until = 0;          // when the current phase ends
  bool firstConnect = true;
  int begins = 0, coreRetries = 0, authFails = 0, events = 0;
  int beginsWhileAssoc = 0, beginsWhileUp = 0;
  int reconnects = 0, reconnectsWhileUp = 0;
  bool stuck = false;          // this association will never get an address
  uint32_t upSince = UINT32_MAX;

  static constexpr uint32_t kScanMs = 3000, kAuthMs = 1000, kDhcpMs = 2000,
                            kBeaconLossMs = 6000;

  bool apBeacons(uint32_t t) const { return !(t >= downAt && t < upAt); }
  bool apAuth(uint32_t t) const { return apBeacons(t) && (t < downAt || t >= authAt); }
  bool linkUp() const { return st == UP; }
  bool associated() const { return st == ASSOC || st == UP; }

  void begin(uint32_t t) {
    begins++;
    if (st == ASSOC) beginsWhileAssoc++;
    if (st == UP) beginsWhileUp++;
    st = TRYING;
    until = t + (apBeacons(t) ? kAuthMs : kScanMs);
  }
  void reconnect(uint32_t t) {
    reconnects++;
    if (st == UP) reconnectsWhileUp++;
    st = TRYING;                 // ASSOC_LEAVE is never retried by the core,
    until = t + (apBeacons(t) ? kAuthMs : kScanMs);   // but this connect is
  }
  // a STA_DISCONNECTED event, and what the core does about it
  void disconnected(uint32_t t, bool reconnectable) {
    events++;
    upSince = UINT32_MAX;
    const bool retry = firstConnect || reconnectable;
    firstConnect = false;
    if (retry) {
      coreRetries++;
      st = TRYING;
      until = t + (apBeacons(t) ? kAuthMs : kScanMs);
    } else {
      st = IDLE;                 // the RC6 state: nobody tries again
    }
  }
  void step(uint32_t t) {
    switch (st) {
      case IDLE: break;
      case TRYING:
        if (t < until) break;
        if (!apBeacons(t)) disconnected(t, true);                 // NO_AP_FOUND
        else if (!apAuth(t)) { authFails++; disconnected(t, false); }   // AUTH_FAIL
        else { st = ASSOC; until = t + kDhcpMs; stuck = (t < dhcpAt); }
        break;
      case ASSOC:
        if (!apBeacons(t)) { st = TRYING; until = t + kBeaconLossMs; break; }
        if (t >= until && !stuck) { st = UP; upSince = t; }
        break;
      case UP:   // BEACON_TIMEOUT once the AP has gone, then NO_AP_FOUND
        if (!apBeacons(t)) { st = TRYING; until = t + kBeaconLossMs; }
        break;
    }
  }
};

constexpr uint32_t kTick = 100;   // a loop pass, coarsely

struct Rig {
  FakeNet net;
  WifiRejoin r;
  uint32_t now = 0;
  bool ssid = true, busy = false, appOn = true;
  int begins = 0, reconnects = 0, downs = 0, ups = 0;
  uint32_t lastBegin = 0, gaps[16] = {}, nGaps = 0;

  WifiRejoinIn in() const { return {ssid, net.linkUp(), net.associated(), busy}; }
  void boot(bool apOk) {
    if (!apOk) { net.downAt = 0; }
    net.begin(now);
    for (uint32_t t = 0; t < 15000; t += kTick) { now += kTick; net.step(now); if (net.linkUp()) break; }
    wifiRejoinInit(&r, now, net.linkUp());
    lastBegin = now;
  }
  void poll() {
    net.step(now);
    if (!appOn) return;
    const uint8_t a = wifiRejoinPoll(&r, now, in());
    if (a & WRJ_DOWN) downs++;
    if (a & WRJ_UP) ups++;
    if (a & WRJ_BEGIN) {
      if (nGaps < 16) gaps[nGaps++] = now - lastBegin;
      lastBegin = now;
      begins++;
      net.begin(now);
    }
    if (a & WRJ_RECONNECT) {
      reconnects++;
      net.reconnect(now);
    }
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += kTick) { now += kTick; poll(); } }
  // until the link is up, at most `ms`; returns when it came up
  uint32_t runUntilUp(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += kTick) { now += kTick; poll(); if (net.linkUp()) return now; }
    return UINT32_MAX;
  }
};

// A connected panel, then the AP restarts: down at +60 s for `outageMs`, its
// authenticator answering `authLagMs` after it beacons again.
Rig restartRig(uint32_t outageMs, uint32_t authLagMs, bool appOn = true) {
  Rig g;
  g.appOn = appOn;
  g.boot(true);
  g.run(60000);
  g.net.downAt = g.now;
  g.net.upAt = g.now + outageMs;
  g.net.authAt = g.net.upAt + authLagMs;
  return g;
}

}  // namespace

// The model can fail (rule 27): RC6 has no app rejoin, and one AUTH_FAIL
// from the restarting router ends the core's reconnection for good. An hour
// later the panel is still offline, as the owner saw for 4.5 min.
TEST(rejoin_model_reproduces_rc6) {
  Rig g = restartRig(90000, 20000, /*appOn=*/false);
  g.run(3600000);
  CHECK(!g.net.linkUp());
  CHECK(g.net.authFails >= 1);
  CHECK_EQ(g.net.st, FakeNet::IDLE);
}

// The same restart with the rejoin: back unaided within cap + 60 s of the AP
// answering (HIL 30), and the app's attempts are what did it.
TEST(rejoin_router_restart_recovers_unaided) {
  Rig g = restartRig(90000, 20000);
  const uint32_t ready = g.net.authAt;
  const uint32_t up = g.runUntilUp(3600000);
  CHECK(up != UINT32_MAX);
  CHECK(up - ready <= 240000u);
  CHECK(g.begins >= 1);
  CHECK_EQ(g.ups, 1);
  CHECK_EQ(g.downs, 1);
  CHECK_EQ(g.net.beginsWhileAssoc, 0);
  CHECK_EQ(g.net.beginsWhileUp, 0);
}

// The power cut: the panel boots with the AP off, and the AP comes up 2+ min
// later. RC6 printed "offline until provisioned" and meant it.
TEST(rejoin_power_cut_recovers_unaided) {
  Rig g;
  g.net.upAt = 150000;
  g.net.authAt = 200000;
  g.boot(false);
  CHECK(!g.net.linkUp());
  const uint32_t up = g.runUntilUp(3600000);
  CHECK(up != UINT32_MAX);
  CHECK(up - g.net.authAt <= 240000u);
  CHECK(g.begins >= 1);
}

// The HIL bound over a sweep of outages and authenticator lags, including the
// worst phase (the AP ready just after an attempt at the cap). Never a begin
// while associated or up.
TEST(rejoin_sweep_bound_holds) {
  int worst = 0;
  for (uint32_t outage = 20000; outage <= 900000; outage += 37000) {
    for (uint32_t lag = 0; lag <= 60000; lag += 15000) {
      Rig g = restartRig(outage, lag);
      const uint32_t up = g.runUntilUp(3600000);
      CHECK(up != UINT32_MAX);
      if (up == UINT32_MAX) continue;
      const uint32_t ready = g.net.authAt;
      CHECK(up >= ready);
      if ((int)((up - ready) / 1000) > worst) worst = (int)((up - ready) / 1000);
      CHECK(up - ready <= 240000u);
      CHECK_EQ(g.net.beginsWhileAssoc, 0);
      CHECK_EQ(g.net.beginsWhileUp, 0);
    }
  }
  CHECK(worst > 0);
}

// A router that comes back whole: the core reconnects by itself and the app
// never needs to try.
TEST(rejoin_core_reconnect_needs_no_app_attempt) {
  Rig g = restartRig(10000, 0);
  const uint32_t up = g.runUntilUp(600000);
  CHECK(up != UINT32_MAX);
  CHECK_EQ(g.begins, 0);
  CHECK_EQ(g.r.attempts, 0u);
}

// The schedule HIL 30 (3) checks, in seconds: 30 after the drop, then 60,
// 120, then 180 for good. Literal on purpose: a change to the constants must
// change the HIL text with it.
TEST(rejoin_schedule_is_30_60_120_then_180) {
  WifiRejoin r;
  wifiRejoinInit(&r, 1000, true);
  const WifiRejoinIn down = {true, false, false, false};
  CHECK_EQ(wifiRejoinPoll(&r, 5000, down), (uint8_t)WRJ_DOWN);   // the drop
  uint32_t t = 5000, last = 5000;
  const uint32_t want[] = {30000, 60000, 120000, 180000, 180000, 180000};
  for (uint32_t w : want) {
    uint32_t got = 0;
    while (t - last < 400000) {
      t += 50;
      if (wifiRejoinPoll(&r, t, down) & WRJ_BEGIN) { got = t - last; break; }
    }
    CHECK_EQ(got, w);
    last = t;
  }
  CHECK_EQ(r.attempts, 6u);
  CHECK_EQ(r.outageAttempts, 6u);
  CHECK_EQ(wifiRejoinNextInMs(&r, t), 180000u);
  CHECK_EQ(wifiRejoinOfflineMs(&r, t), t - 5000);
}

TEST(rejoin_constants_match_the_hil) {
  CHECK_EQ((uint32_t)AR_WIFI_REJOIN_FIRST_MS, 30000u);
  CHECK_EQ((uint32_t)AR_WIFI_REJOIN_CAP_MS, 180000u);
}

// One attempt per due time, not one per loop pass.
TEST(rejoin_one_begin_per_due) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn down = {true, false, false, false};
  int n = 0;
  for (uint32_t t = 0; t <= 30000 + 59000; t += 2) n += (wifiRejoinPoll(&r, t, down) & WRJ_BEGIN) ? 1 : 0;
  CHECK_EQ(n, 1);
}

TEST(rejoin_never_without_a_stored_network) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn noSsid = {false, false, false, false};
  int n = 0;
  for (uint32_t t = 0; t <= 3600000; t += 100) n += (wifiRejoinPoll(&r, t, noSsid) & WRJ_BEGIN) ? 1 : 0;
  CHECK_EQ(n, 0);
  CHECK_EQ(r.attempts, 0u);
}

TEST(rejoin_never_while_up) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, true);
  const WifiRejoinIn up = {true, true, true, false};
  int n = 0;
  for (uint32_t t = 0; t <= 3600000; t += 100) n += wifiRejoinPoll(&r, t, up) ? 1 : 0;
  CHECK_EQ(n, 0);
  CHECK_EQ(wifiRejoinNextInMs(&r, 3600000), 0u);
  CHECK_EQ(wifiRejoinOfflineMs(&r, 3600000), 0u);
}

// Associated but no address yet (DHCP), or the lease lost: begin() would
// make the core disconnect with eraseap=true first (STA.cpp:381), an NVS
// erase and rewrite. The core is still working on it; hold -- below the
// ceiling -- and leaving the association restarts the wait at 30 s.
TEST(rejoin_never_while_associated) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn assoc = {true, false, true, false};
  int n = 0;
  for (uint32_t t = 0; t < 179000; t += 100) n += wifiRejoinPoll(&r, t, assoc) ? 1 : 0;
  CHECK_EQ(n, 0);
  const WifiRejoinIn down = {true, false, false, false};
  CHECK(!(wifiRejoinPoll(&r, 179000, down) & WRJ_BEGIN));
  CHECK(!(wifiRejoinPoll(&r, 179000 + 29900, down) & WRJ_BEGIN));
  CHECK(wifiRejoinPoll(&r, 179000 + 30000, down) & WRJ_BEGIN);
}

// Round 2, MEDIUM-1 (both reviews); round 3, code MEDIUM-A. Associated with
// no address for the ceiling (180 s, literal: HIL 30 quotes it) gets the
// non-erasing action, never BEGIN. WiFi.reconnect() drops the association
// (esp_wifi_disconnect first, STA.cpp:572-577), so the loop sees the station
// unassociated for at least a pass before it associates again -- and each
// association starts its own ceiling. With DHCP held off the schedule is
// therefore flat: one RECONNECT 180 s after EVERY association, not the
// backoff's 60, 120, 180 (round 2's test held the station associated through
// its own RECONNECT, which the device cannot do).
TEST(rejoin_associated_without_address_reconnects_after_the_ceiling) {
  CHECK_EQ((uint32_t)AR_WIFI_REJOIN_ASSOC_CEIL_MS, 180000u);
  WifiRejoin r;
  wifiRejoinInit(&r, 0, true);
  const WifiRejoinIn assoc = {true, false, true, false};
  const WifiRejoinIn gone = {true, false, false, false};
  CHECK_EQ(wifiRejoinPoll(&r, 1000, assoc), (uint8_t)WRJ_DOWN);   // lease lost
  uint32_t t = 1000, assocAt = 1000;
  int begins = 0;
  for (int i = 0; i < 5; i++) {
    uint32_t got = 0;
    while (t - assocAt < 400000) {
      t += 50;
      const uint8_t a = wifiRejoinPoll(&r, t, assoc);
      if (a & WRJ_BEGIN) begins++;
      if (a & WRJ_RECONNECT) { got = t - assocAt; break; }
    }
    CHECK_EQ(got, 180000u);
    // the reconnect's own drop: unassociated for a pass (here 2 s, the
    // re-association's scan and handshake), then associated again
    for (uint32_t k = 0; k < 2000; k += 50) {
      t += 50;
      const uint8_t a = wifiRejoinPoll(&r, t, gone);
      CHECK_EQ(a & (WRJ_BEGIN | WRJ_RECONNECT), 0);
    }
    assocAt = t + 50;
    t += 50;
    CHECK_EQ(wifiRejoinPoll(&r, t, assoc) & (WRJ_BEGIN | WRJ_RECONNECT), 0);
  }
  CHECK_EQ(begins, 0);
  CHECK_EQ(r.attempts, 5u);
  CHECK_EQ(r.outageAttempts, 5u);
}

// Round 4, code NEW-LOW-2. The flat schedule must not depend on a loop pass
// catching the station unassociated between esp_wifi_disconnect() and the
// new association: a long stall in one stage can hide that gap. The
// RECONNECT itself ends the association, so the next pass that sees
// "associated" starts a fresh 180 s ceiling either way.
TEST(rejoin_reconnect_ends_the_association_even_unseen) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, true);
  const WifiRejoinIn assoc = {true, false, true, false};
  CHECK_EQ(wifiRejoinPoll(&r, 1000, assoc), (uint8_t)WRJ_DOWN);
  uint32_t t = 1000, last = 0;
  int begins = 0;
  for (int i = 0; i < 4; i++) {
    uint32_t got = 0;
    for (uint32_t k = 0; k < 400000; k += 50) {
      t += 50;
      const uint8_t a = wifiRejoinPoll(&r, t, assoc);   // never seen dropping
      if (a & WRJ_BEGIN) begins++;
      if (a & WRJ_RECONNECT) { got = t; break; }
    }
    // the first ceiling counts from the poll at 1000; each later one from
    // the first pass after the RECONNECT, 50 ms on
    CHECK_EQ(got - (i ? last + 50 : 1000u), 180000u);
    last = got;
  }
  CHECK_EQ(begins, 0);
  CHECK_EQ(r.attempts, 4u);
}

// A RECONNECT the station does not come back from (it drops and stays
// unassociated) gets the unassociated path 30 s after the reconnect, as
// any end of an association does -- not the doubled backoff's 60 s.
TEST(rejoin_reconnect_then_unassociated_begins_30_s_on) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, true);
  const WifiRejoinIn assoc = {true, false, true, false};
  const WifiRejoinIn gone = {true, false, false, false};
  uint32_t t = 1000, rc = 0;
  wifiRejoinPoll(&r, t, assoc);
  while (!rc && t < 400000) { t += 50; if (wifiRejoinPoll(&r, t, assoc) & WRJ_RECONNECT) rc = t; }
  CHECK_EQ(rc, 181000u);
  uint32_t got = 0;
  while (!got && t < rc + 400000) { t += 50; if (wifiRejoinPoll(&r, t, gone) & WRJ_BEGIN) got = t; }
  CHECK(got >= rc + 30000u && got <= rc + 30050u);
}

// Round 3, code LOW-B row 1. The link coming up ends an addressless
// association too: a later outage that drops straight to "associated, no
// address" starts a fresh ceiling there, not one dated from the earlier
// association (which would make its first RECONNECT come early).
TEST(rejoin_up_ends_the_association_ceiling) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, true);
  const WifiRejoinIn assoc = {true, false, true, false};
  const WifiRejoinIn up = {true, true, true, false};
  int n = 0;
  for (uint32_t t = 1000; t < 100000; t += 100) n += (wifiRejoinPoll(&r, t, assoc) & WRJ_RECONNECT) ? 1 : 0;
  CHECK_EQ(n, 0);                                   // 99 s without an address
  for (uint32_t t = 100000; t < 400000; t += 100) wifiRejoinPoll(&r, t, up);   // DHCP answered
  // lease lost at 400 s: the ceiling counts from here, 180 s, not from 1 s
  uint32_t got = 0;
  for (uint32_t t = 400000; t < 800000; t += 100) {
    if (wifiRejoinPoll(&r, t, assoc) & WRJ_RECONNECT) { got = t; break; }
  }
  CHECK_EQ(got, 400000u + 180000u);
}

// The ceiling is continuous association: a hold for the Wi-Fi screen or a
// spell unassociated starts it again.
TEST(rejoin_association_ceiling_is_continuous) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn assoc = {true, false, true, false};
  const WifiRejoinIn busy = {true, false, true, true};
  const WifiRejoinIn down = {true, false, false, false};
  int n = 0;
  for (uint32_t t = 0; t < 170000; t += 100) n += (wifiRejoinPoll(&r, t, assoc) & WRJ_RECONNECT) ? 1 : 0;
  for (uint32_t t = 170000; t < 175000; t += 100) n += wifiRejoinPoll(&r, t, busy) ? 1 : 0;
  for (uint32_t t = 175000; t < 340000; t += 100) n += (wifiRejoinPoll(&r, t, assoc) & WRJ_RECONNECT) ? 1 : 0;
  CHECK_EQ(n, 0);                                 // 165 s since the hold ended
  CHECK(wifiRejoinPoll(&r, 355000, assoc) & WRJ_RECONNECT);
  CHECK(!(wifiRejoinPoll(&r, 355100, down) & WRJ_BEGIN));
  n = 0;
  for (uint32_t t = 355100; t < 355100 + 179000; t += 100) {
    const WifiRejoinIn& in = (t < 356000) ? down : assoc;   // reassociated
    n += (wifiRejoinPoll(&r, t, in) & WRJ_RECONNECT) ? 1 : 0;
  }
  CHECK_EQ(n, 0);
}

// The stalled-lease shape end to end: the AP and its authenticator are back,
// its DHCP server answers 20 s later, and the association made before that
// never gets an address. RC6-with-the-round-1-rejoin held for good; the
// ceiling's reconnect recovers within ceiling + 60 s of DHCP answering, with
// no begin() while associated.
TEST(rejoin_stuck_association_recovers_unaided) {
  Rig g = restartRig(60000, 0);
  g.net.dhcpAt = g.net.authAt + 20000;
  const uint32_t up = g.runUntilUp(3600000);
  CHECK(up != UINT32_MAX);
  if (up != UINT32_MAX) CHECK(up - g.net.dhcpAt <= 240000u);
  CHECK(g.reconnects >= 1);
  CHECK_EQ(g.net.beginsWhileAssoc, 0);
  CHECK_EQ(g.net.reconnectsWhileUp, 0);
}

// Round 2, LOW-4. A first provisioning is not an outage: with no network
// stored there is no DOWN to report and no "link back" when the first run's
// connect lands.
TEST(rejoin_no_outage_lines_without_a_stored_network) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn none = {false, false, false, false};
  const WifiRejoinIn up = {true, true, true, false};
  for (uint32_t t = 0; t < 60000; t += 100) wifiRejoinPoll(&r, t, none);
  CHECK_EQ(wifiRejoinPoll(&r, 60000, up), (uint8_t)WRJ_NONE);
  WifiRejoin q;
  wifiRejoinInit(&q, 0, true);
  const WifiRejoinIn upNoSsid = {false, true, true, false};
  wifiRejoinPoll(&q, 100, upNoSsid);
  CHECK_EQ(wifiRejoinPoll(&q, 200, none), (uint8_t)WRJ_NONE);
  // a boot with a stored network that failed is an outage, and says so
  WifiRejoin b;
  wifiRejoinInit(&b, 0, false);
  const WifiRejoinIn down = {true, false, false, false};
  wifiRejoinPoll(&b, 100, down);
  CHECK_EQ(wifiRejoinPoll(&b, 200, up), (uint8_t)WRJ_UP);
}

// Round 2, MEDIUM-2. The rejoin skips begin()'s esp_wifi_set_config() (an
// NVS write with WiFi.persistent on) when the core already holds the stored
// network. wifi_config_t carries the SSID in 32 bytes and the passphrase in
// 64, NUL-terminated only when shorter (STA.cpp:43-53, :400-405).
namespace {
struct CoreCfg { uint8_t ssid[32]; uint8_t pass[64]; };
CoreCfg cfg(const char* ssid, size_t ns, const char* pass, size_t np) {
  CoreCfg c;
  memset(&c, 0, sizeof c);
  memcpy(c.ssid, ssid, ns);
  memcpy(c.pass, pass, np);
  return c;
}
}  // namespace

TEST(rejoin_core_config_match) {
  CoreCfg c = cfg("home-net", 9, "secret-pass", 12);
  CHECK(wifiCoreConfigMatches(c.ssid, c.pass, "home-net", "secret-pass"));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, "home-ne", "secret-pass"));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, "home-net2", "secret-pass"));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, "home-net", "secret-pas"));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, "home-net", ""));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, nullptr, "secret-pass"));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, "", ""));        // never an empty SSID
  // an open network: no passphrase was copied, the field is all zeros
  CoreCfg o = cfg("open", 5, "", 0);
  CHECK(wifiCoreConfigMatches(o.ssid, o.pass, "open", ""));
  CHECK(!wifiCoreConfigMatches(o.ssid, o.pass, "open", "x"));
  // the core cleared by disconnect(eraseap): nothing matches
  CoreCfg z = cfg("", 0, "", 0);
  CHECK(!wifiCoreConfigMatches(z.ssid, z.pass, "open", ""));
}

TEST(rejoin_core_config_match_full_width_fields) {
  const char* s32 = "abcdefghijklmnopqrstuvwxyz012345";                 // 32
  const char* p64 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  CoreCfg c = cfg(s32, 32, p64, 64);                                      // no NULs
  CHECK(wifiCoreConfigMatches(c.ssid, c.pass, s32, p64));
  CHECK(!wifiCoreConfigMatches(c.ssid, c.pass, "abcdefghijklmnopqrstuvwxyz0123456", p64));  // 33
  CoreCfg d = cfg(s32, 31, p64, 63);   // one short, NUL after
  CHECK(!wifiCoreConfigMatches(d.ssid, d.pass, s32, p64));
  CHECK(wifiCoreConfigMatches(d.ssid, d.pass, "abcdefghijklmnopqrstuvwxyz01234",
                              "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcde"));
}

// The Wi-Fi screen owns the station while it is up: no attempt however long,
// and after it is left the wait starts again from the first step (the screen
// just resumed the stored network itself).
TEST(rejoin_holds_for_the_wifi_screen_then_waits_from_the_release) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, true);
  const WifiRejoinIn down = {true, false, false, false};
  const WifiRejoinIn busy = {true, false, false, true};
  wifiRejoinPoll(&r, 1000, down);
  // well into the backoff: two attempts
  int n = 0;
  for (uint32_t t = 1000; t <= 100000; t += 100) n += (wifiRejoinPoll(&r, t, down) & WRJ_BEGIN) ? 1 : 0;
  CHECK_EQ(n, 2);
  n = 0;
  for (uint32_t t = 100000; t <= 1000000; t += 100) n += (wifiRejoinPoll(&r, t, busy) & WRJ_BEGIN) ? 1 : 0;
  CHECK_EQ(n, 0);
  CHECK(!(wifiRejoinPoll(&r, 1000000 + 29900, down) & WRJ_BEGIN));
  CHECK(wifiRejoinPoll(&r, 1000000 + 30000, down) & WRJ_BEGIN);
  CHECK_EQ(wifiRejoinNextInMs(&r, 1030000), 60000u);
}

// A network forgotten mid-outage stops the attempts.
TEST(rejoin_stops_when_the_network_is_forgotten) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn down = {true, false, false, false};
  const WifiRejoinIn gone = {false, false, false, false};
  CHECK(wifiRejoinPoll(&r, 30000, down) & WRJ_BEGIN);
  int n = 0;
  for (uint32_t t = 30000; t <= 1000000; t += 100) n += (wifiRejoinPoll(&r, t, gone) & WRJ_BEGIN) ? 1 : 0;
  CHECK_EQ(n, 0);
}

// A connect forgets the backoff: the next outage starts at 30 s again. The
// outage's figures survive the UP poll for its log line.
TEST(rejoin_connect_resets_the_backoff) {
  WifiRejoin r;
  wifiRejoinInit(&r, 0, false);
  const WifiRejoinIn down = {true, false, false, false};
  const WifiRejoinIn up = {true, true, true, false};
  int n = 0;
  uint32_t t = 0;
  for (; t <= 400000; t += 100) n += (wifiRejoinPoll(&r, t, down) & WRJ_BEGIN) ? 1 : 0;
  CHECK_EQ(n, 4);                                   // 30, 90, 210, 390
  CHECK_EQ(wifiRejoinPoll(&r, t, up), (uint8_t)WRJ_UP);
  CHECK_EQ(r.outageAttempts, 4u);
  CHECK_EQ(r.lastOutageMs, t);
  CHECK_EQ(wifiRejoinPoll(&r, t + 100, up), (uint8_t)WRJ_NONE);
  const uint32_t drop = t + 5000;
  CHECK_EQ(wifiRejoinPoll(&r, drop, down), (uint8_t)WRJ_DOWN);
  CHECK_EQ(r.outageAttempts, 0u);
  CHECK(!(wifiRejoinPoll(&r, drop + 29999, down) & WRJ_BEGIN));
  CHECK(wifiRejoinPoll(&r, drop + 30000, down) & WRJ_BEGIN);
  CHECK_EQ(r.attempts, 5u);
}

// The boot's own begin() was the first attempt: a boot that failed to
// connect reports no DOWN of its own and waits 30 s from the init.
TEST(rejoin_boot_offline_waits_from_init) {
  WifiRejoin r;
  wifiRejoinInit(&r, 15000, false);
  const WifiRejoinIn down = {true, false, false, false};
  CHECK_EQ(wifiRejoinPoll(&r, 15100, down), (uint8_t)WRJ_NONE);
  CHECK(!(wifiRejoinPoll(&r, 44999, down) & WRJ_BEGIN));
  CHECK_EQ(wifiRejoinPoll(&r, 45000, down), (uint8_t)WRJ_BEGIN);
  CHECK_EQ(wifiRejoinOfflineMs(&r, 45000), 30000u);
}

// Safe across the 49-day millis() wrap.
TEST(rejoin_survives_millis_wrap) {
  WifiRejoin r;
  const uint32_t nearWrap = 0xFFFFFFFFu - 10000u;
  wifiRejoinInit(&r, nearWrap - 1000, true);
  const WifiRejoinIn down = {true, false, false, false};
  CHECK_EQ(wifiRejoinPoll(&r, nearWrap, down), (uint8_t)WRJ_DOWN);
  CHECK(!(wifiRejoinPoll(&r, nearWrap + 29000u, down) & WRJ_BEGIN));
  CHECK(wifiRejoinPoll(&r, nearWrap + 30000u, down) & WRJ_BEGIN);
  CHECK_EQ(wifiRejoinOfflineMs(&r, nearWrap + 30000u), 30000u);
}

// --- who owns the station (logic/wifi_flow) ---

// A scan or a connect in flight owns it whatever is on screen: leaving
// mid-scan defers the resume to the scan's end (wifiFlowLeave).
TEST(wf_owns_station_while_a_flow_is_in_flight) {
  WifiFlow f;
  wifiFlowInit(&f);
  CHECK(!wifiFlowOwnsStation(&f, false, false));
  wifiFlowScan(&f, 0, false);
  CHECK(wifiFlowOwnsStation(&f, false, false));
  wifiFlowInit(&f);
  wifiFlowConnect(&f, 0);
  CHECK(wifiFlowOwnsStation(&f, false, false));
}

// Idle, it owns the station while its list is up (the station may be stopped
// for the scan) or while its own password / network-name editor is.
TEST(wf_owns_station_while_its_screens_are_up) {
  WifiFlow f;
  wifiFlowInit(&f);
  CHECK(wifiFlowOwnsStation(&f, true, false));
  CHECK(wifiFlowOwnsStation(&f, false, true));
  CHECK(!wifiFlowOwnsStation(&f, false, false));
}
