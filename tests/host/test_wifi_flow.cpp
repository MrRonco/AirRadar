// Host tests for logic/wifi_flow: the touchscreen's Wi-Fi scan and connect
// state machine. The owner's report: on a freshly erased panel, one wrong
// password and RESCAN never listed a network again until a power cycle.
#include "minitest.h"
#include "logic/wifi_flow.h"
#include "config.h"
#include <stdint.h>

namespace {

// The esp32 core 3.3.10 station, as far as the flow depends on it.
//  - begin() starts a connect. Wrong credentials never connect, and while
//    auto-reconnect is on every failure re-arms the attempt (STA.cpp:160-173;
//    a 4-way handshake timeout is "reconnectable", STA.cpp:71). Auto-reconnect
//    defaults on (STA.cpp:239).
//  - disconnect() is a local ASSOC_LEAVE, which is not retried (STA.cpp:159),
//    but a failure event already queued still re-arms the connect while
//    auto-reconnect is on. Modelled pessimistically: with auto-reconnect on,
//    disconnect() alone does not stop it.
//  - Stopping is asynchronous: `stopLag` polls pass before it takes effect.
//  - scanNetworks() is refused while connecting (esp_wifi.h:522,
//    ESP_ERR_WIFI_STATE), and then scanComplete() answers FAILED because no
//    scan was started (WiFiScan.cpp:106 and :171).
struct FakeSta {
  bool goodCreds = false;
  bool connecting = false, connected = false, autoRe = true;
  bool scanRunning = false, scanDone = false;
  int  stopLag = 0, stopIn = -1;
  int  aps = 5, scansStarted = 0, scansRefused = 0, resumes = 0;

  void begin(bool good) {
    goodCreds = good;
    connected = false;
    connecting = true;
    stopIn = -1;
  }
  void disconnect() {
    connected = false;
    if (autoRe) return;                       // a queued failure re-arms it
    if (stopLag == 0) connecting = false;
    else if (stopIn < 0) stopIn = stopLag;    // a stop in flight is not restarted
  }
  void scanStart() {
    scanDone = false;
    if (connecting) { scansRefused++; scanRunning = false; return; }
    scansStarted++;
    scanRunning = true;
  }
  int scanComplete() const {
    if (scanDone) return aps;
    if (scanRunning) return WF_SCAN_RUNNING;
    return WF_SCAN_FAILED;
  }
  // One poll's worth of radio time.
  void step() {
    if (scanRunning) { scanRunning = false; scanDone = true; }
    if (stopIn > 0) stopIn--;
    else if (stopIn == 0) { connecting = false; stopIn = -1; }
    if (connecting && goodCreds) { connecting = false; connected = true; }
    // a bad attempt fails and, with auto-reconnect on, goes straight back to
    // connecting; with it off, the failure ends the attempt
    if (connecting && !goodCreds && !autoRe && stopIn < 0) connecting = false;
  }
};

struct Rig {
  FakeSta sta;
  WifiFlow f;
  uint32_t now = 1000;
  uint16_t seen = 0;          // every action returned so far
  int lists = 0, scanFails = 0, commits = 0, connFails = 0;
  bool pickGood = false;

  Rig() { wifiFlowInit(&f); }
  // The executor, in the documented bit order. This is a COPY of wifiRun()
  // in ui_settings.cpp (review C-L4): a reordered wifiRun() still passes
  // here. The harness's --check wifi runs the real one and is what proves
  // the executor; this suite proves the decisions.
  void run(uint16_t a) {
    seen |= a;
    if (a & WFA_STOP_STA) { sta.autoRe = false; sta.disconnect(); }
    if (a & WFA_CONN_FAIL) connFails++;
    if (a & WFA_SCAN) sta.scanStart();
    if (a & WFA_LIST) lists++;
    if (a & WFA_SCAN_FAIL) scanFails++;
    if (a & WFA_BEGIN) { sta.autoRe = true; sta.begin(pickGood); }
    if (a & WFA_COMMIT) commits++;
    if (a & WFA_RESUME) { sta.autoRe = true; sta.begin(true); sta.resumes++; }
  }
  void scan() { run(wifiFlowScan(&f, now, sta.connected)); }
  void connect(bool good) { pickGood = good; run(wifiFlowConnect(&f, now)); }
  void poll() { sta.step(); run(wifiFlowPoll(&f, now, sta.scanComplete(), sta.connected)); }
  // UI ticks are 250 ms apart (AR_UI_TICK_MS).
  void wait(uint32_t ms) { for (uint32_t t = 0; t < ms; t += AR_UI_TICK_MS) { now += AR_UI_TICK_MS; poll(); } }
  void leave(bool haveStored) { run(wifiFlowLeave(&f, sta.connected, haveStored)); }
};

}  // namespace

// The order of the bits IS the fix: the executor runs them low to high.
// A tripwire against renumbering, not evidence of behaviour (review C-L4).
TEST(wf_stop_runs_before_scan_and_begin_after) {
  CHECK(WFA_STOP_STA < WFA_SCAN);
  CHECK(WFA_SCAN_UI < WFA_SCAN);
  CHECK(WFA_SCAN < WFA_BEGIN);
  CHECK(WFA_SCAN < WFA_RESUME);
}

// The owner's report, step by step.
TEST(wf_wrong_password_then_rescan_lists_networks) {
  Rig r;
  r.scan();
  r.wait(1000);
  CHECK_EQ(r.lists, 1);
  r.connect(false);                          // the wrong password
  r.wait(AR_WIFI_CONNECT_TIMEOUT_MS + 1000);
  CHECK_EQ(r.connFails, 1);
  CHECK_EQ(r.commits, 0);
  CHECK_EQ(r.lists, 2);                      // the list comes back by itself
  CHECK_EQ(r.scanFails, 0);
  CHECK(!r.sta.connecting);                  // nothing left retrying
  for (int i = 0; i < 3; i++) {              // and RESCAN keeps working
    r.scan();
    r.wait(1000);
  }
  CHECK_EQ(r.lists, 5);
  CHECK_EQ(r.scanFails, 0);
  CHECK_EQ(r.sta.scansRefused, 0);
  // then the right password connects
  r.connect(true);
  r.wait(1000);
  CHECK_EQ(r.commits, 1);
}

// RESCAN pressed while "Connecting..." is still on screen abandons the attempt.
TEST(wf_rescan_while_connecting_stops_the_attempt) {
  Rig r;
  r.connect(false);
  r.wait(2000);
  r.scan();
  CHECK(r.seen & WFA_STOP_STA);
  r.wait(1000);
  CHECK_EQ(r.lists, 1);
  CHECK_EQ(r.f.phase, WFP_IDLE);
  r.wait(AR_WIFI_CONNECT_TIMEOUT_MS + 1000);   // the dead connect never times out later
  CHECK_EQ(r.connFails, 0);
}

// Stopping is asynchronous; a scan refused in the meantime is retried.
TEST(wf_a_scan_refused_during_the_stop_is_retried) {
  Rig r;
  r.sta.stopLag = 3;
  r.connect(false);
  r.wait(AR_WIFI_CONNECT_TIMEOUT_MS + AR_WIFI_SCAN_TIMEOUT_MS);
  CHECK(r.sta.scansRefused >= 1);
  CHECK_EQ(r.lists, 1);
  CHECK_EQ(r.scanFails, 0);
}

// A station that is up keeps its link: scanning works while associated.
TEST(wf_scan_while_connected_keeps_the_link) {
  Rig r;
  r.connect(true);
  r.wait(500);
  CHECK(r.sta.connected);
  r.seen = 0;
  r.scan();
  CHECK(!(r.seen & WFA_STOP_STA));
  r.wait(1000);
  CHECK(r.sta.connected);
  CHECK_EQ(r.lists, 1);
}

// Retries are paced and bounded: a scan that can never start ends in the
// "Scan failed" message, not in a loop.
TEST(wf_retries_are_paced_and_bounded) {
  WifiFlow f;
  wifiFlowInit(&f);
  uint32_t now = 5000;
  uint16_t a = wifiFlowScan(&f, now, false);
  CHECK(a & WFA_SCAN);
  int starts = 1, fails = 0;
  for (int i = 0; i < 200; i++) {
    now += 50;
    a = wifiFlowPoll(&f, now, WF_SCAN_FAILED, false);
    if (a & WFA_SCAN) {
      starts++;
      CHECK(a & WFA_STOP_STA);
      CHECK(!(a & WFA_SCAN_UI));            // a retry does not repaint the list
    }
    if (a & WFA_SCAN_FAIL) fails++;
  }
  CHECK_EQ(starts, AR_WIFI_SCAN_TRIES);
  CHECK_EQ(fails, 1);
  CHECK_EQ(f.phase, WFP_IDLE);
  // pacing: no retry inside AR_WIFI_SCAN_RETRY_MS of the last start
  wifiFlowInit(&f);
  now = 9000;
  wifiFlowScan(&f, now, false);
  CHECK_EQ(wifiFlowPoll(&f, now + AR_WIFI_SCAN_RETRY_MS - 1, WF_SCAN_FAILED, false), WFA_NONE);
  CHECK(wifiFlowPoll(&f, now + AR_WIFI_SCAN_RETRY_MS, WF_SCAN_FAILED, false) & WFA_SCAN);
}

// A refused scan on a CONNECTED station is retried without stopping it.
TEST(wf_retry_on_a_connected_station_does_not_stop_it) {
  WifiFlow f;
  wifiFlowInit(&f);
  wifiFlowScan(&f, 100, true);
  const uint16_t a = wifiFlowPoll(&f, 100 + AR_WIFI_SCAN_RETRY_MS, WF_SCAN_FAILED, true);
  CHECK(a & WFA_SCAN);
  CHECK(!(a & WFA_STOP_STA));
}

TEST(wf_a_scan_that_never_finishes_times_out) {
  WifiFlow f;
  wifiFlowInit(&f);
  wifiFlowScan(&f, 100, false);
  CHECK_EQ(wifiFlowPoll(&f, 100 + AR_WIFI_SCAN_TIMEOUT_MS, WF_SCAN_RUNNING, false), WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 101 + AR_WIFI_SCAN_TIMEOUT_MS, WF_SCAN_RUNNING, false), WFA_SCAN_FAIL);
  CHECK_EQ(f.phase, WFP_IDLE);
  CHECK_EQ(wifiFlowPoll(&f, 200 + AR_WIFI_SCAN_TIMEOUT_MS, WF_SCAN_RUNNING, false), WFA_NONE);
}

// Review C-L4: the connect timeout's exact boundary, as the scan's has. A
// `>=` there passed all 266 tests.
TEST(wf_a_connect_times_out_after_the_timeout_not_at_it) {
  WifiFlow f;
  wifiFlowInit(&f);
  wifiFlowConnect(&f, 100);
  CHECK_EQ(wifiFlowPoll(&f, 100 + AR_WIFI_CONNECT_TIMEOUT_MS, WF_SCAN_FAILED, false), WFA_NONE);
  CHECK_EQ(f.phase, WFP_CONNECTING);
  CHECK(wifiFlowPoll(&f, 101 + AR_WIFI_CONNECT_TIMEOUT_MS, WF_SCAN_FAILED, false) & WFA_CONN_FAIL);
}

TEST(wf_connect_succeeds_and_commits_once) {
  WifiFlow f;
  wifiFlowInit(&f);
  CHECK(wifiFlowConnect(&f, 100) & WFA_BEGIN);
  CHECK_EQ(wifiFlowPoll(&f, 200, WF_SCAN_FAILED, false), WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 300, WF_SCAN_FAILED, true), WFA_COMMIT);
  CHECK_EQ(wifiFlowPoll(&f, 400, WF_SCAN_FAILED, true), WFA_NONE);
}

// Every timeout survives the millis() wrap.
TEST(wf_timeouts_are_wrap_safe) {
  WifiFlow f;
  wifiFlowInit(&f);
  const uint32_t t0 = 0xFFFFFF00u;
  wifiFlowConnect(&f, t0);
  CHECK_EQ(wifiFlowPoll(&f, t0 + 1000, WF_SCAN_FAILED, false), WFA_NONE);
  CHECK(wifiFlowPoll(&f, t0 + AR_WIFI_CONNECT_TIMEOUT_MS + 1, WF_SCAN_FAILED, false) & WFA_CONN_FAIL);
  wifiFlowInit(&f);
  wifiFlowScan(&f, t0, false);
  CHECK_EQ(wifiFlowPoll(&f, t0 + 1000, WF_SCAN_RUNNING, false), WFA_NONE);
}

// Leaving the screen after a stop resumes the stored network, or a device
// whose router was briefly down would stay offline until a reboot.
TEST(wf_leaving_resumes_the_stored_network) {
  Rig r;
  r.sta.begin(false);                        // stored network unreachable at boot
  r.scan();
  r.wait(1000);
  CHECK_EQ(r.lists, 1);
  CHECK(!r.sta.autoRe);
  r.leave(true);
  CHECK_EQ(r.sta.resumes, 1);
  CHECK(r.sta.autoRe);                       // rule 2's re-association stays armed
  r.wait(500);
  CHECK(r.sta.connected);
}

TEST(wf_leaving_without_a_stored_network_or_while_up_does_nothing) {
  WifiFlow f;
  wifiFlowInit(&f);
  CHECK_EQ(wifiFlowLeave(&f, false, false), WFA_NONE);
  CHECK_EQ(wifiFlowLeave(&f, true, true), WFA_NONE);
}

// Review S-M1. Left while CONNECTING (the close button, or first-run NEXT):
// BEGIN had already dropped the stored link for the new attempt, and leave
// returned nothing. The connect timeout then stopped the station with
// auto-reconnect off and nothing was ever resumed: offline until a power
// cycle. Leaving abandons the attempt and resumes the stored network.
TEST(wf_leaving_mid_connect_resumes_the_stored_network) {
  WifiFlow f;
  wifiFlowInit(&f);
  wifiFlowConnect(&f, 1000);
  CHECK_EQ(wifiFlowLeave(&f, false, true), WFA_STOP_STA | WFA_RESUME);
  CHECK_EQ(f.phase, WFP_IDLE);
  // the abandoned attempt never times out later into a stopped station
  CHECK_EQ(wifiFlowPoll(&f, 1001 + AR_WIFI_CONNECT_TIMEOUT_MS, WF_SCAN_FAILED, false), WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 1001 + AR_WIFI_CONNECT_TIMEOUT_MS, WF_SCAN_FAILED, true), WFA_NONE);
  // whatever the link reports at that moment
  wifiFlowInit(&f);
  wifiFlowConnect(&f, 1000);
  CHECK_EQ(wifiFlowLeave(&f, true, true), WFA_STOP_STA | WFA_RESUME);
  // nothing stored: the attempt is still abandoned, with nothing to resume
  wifiFlowInit(&f);
  wifiFlowConnect(&f, 1000);
  CHECK_EQ(wifiFlowLeave(&f, false, false), WFA_STOP_STA);
  CHECK_EQ(f.phase, WFP_IDLE);
}

// The same against the station model: a wrong password for another network,
// leave during "Connecting...", and wait well past the connect timeout.
TEST(wf_rig_left_mid_connect_ends_on_the_stored_network) {
  Rig r;
  r.connect(false);
  r.wait(2000);
  r.leave(true);
  r.wait(AR_WIFI_CONNECT_TIMEOUT_MS + AR_WIFI_SCAN_TIMEOUT_MS);
  CHECK(r.sta.connected);                    // back on the stored network
  CHECK(r.sta.autoRe);                       // and rule 2's re-association armed
  CHECK_EQ(r.sta.resumes, 1);
  CHECK_EQ(r.connFails, 0);
  CHECK_EQ(r.commits, 0);                    // the abandoned network is never stored
  CHECK_EQ(r.f.phase, WFP_IDLE);
}

// Left mid-scan: the scan finishes first, then the stored network resumes.
TEST(wf_leaving_mid_scan_resumes_after_the_scan) {
  WifiFlow f;
  wifiFlowInit(&f);
  wifiFlowScan(&f, 10, false);
  CHECK_EQ(wifiFlowLeave(&f, false, true), WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 20, WF_SCAN_RUNNING, false), WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 30, 4, false), WFA_LIST | WFA_RESUME);
  CHECK_EQ(wifiFlowPoll(&f, 40, 4, false), WFA_NONE);
  // and a scan that fails after the leave resumes too
  wifiFlowInit(&f);
  wifiFlowScan(&f, 10, false);
  wifiFlowLeave(&f, false, true);
  CHECK_EQ(wifiFlowPoll(&f, 11 + AR_WIFI_SCAN_TIMEOUT_MS, WF_SCAN_RUNNING, false),
           WFA_SCAN_FAIL | WFA_RESUME);
  // a new scan request forgets an old leave
  wifiFlowInit(&f);
  wifiFlowScan(&f, 10, false);
  wifiFlowLeave(&f, false, true);
  wifiFlowScan(&f, 20, false);
  CHECK_EQ(wifiFlowPoll(&f, 30, 4, false), WFA_LIST);
}

TEST(wf_idle_poll_does_nothing) {
  WifiFlow f;
  wifiFlowInit(&f);
  CHECK_EQ(wifiFlowPoll(&f, 10, WF_SCAN_FAILED, false), WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 10, 3, true), WFA_NONE);
}

// Review S-L3. While a connect is in flight, "up" means associated with the
// network that was picked, not merely WL_CONNECTED: the old link can still
// read connected on the first poll after begin(), and committing on that
// stored the new network's unverified password over the working one.
TEST(wf_a_connect_is_up_only_on_the_picked_network) {
  WifiFlow f;
  wifiFlowInit(&f);
  wifiFlowConnect(&f, 100);
  CHECK(!wifiFlowStaUp(&f, true, "old-net", "new-net"));    // the stale link
  CHECK(!wifiFlowStaUp(&f, true, "", "new-net"));           // no AP record yet
  CHECK(!wifiFlowStaUp(&f, true, nullptr, "new-net"));
  CHECK(!wifiFlowStaUp(&f, false, "new-net", "new-net"));
  CHECK(!wifiFlowStaUp(&f, true, "new-net", nullptr));
  CHECK(!wifiFlowStaUp(&f, true, "new-net2", "new-net"));   // whole name
  CHECK(!wifiFlowStaUp(&f, true, "New-net", "new-net"));    // SSIDs are bytes
  CHECK(wifiFlowStaUp(&f, true, "new-net", "new-net"));
  // and the poll commits only on that
  CHECK_EQ(wifiFlowPoll(&f, 200, WF_SCAN_FAILED, wifiFlowStaUp(&f, true, "old-net", "new-net")),
           WFA_NONE);
  CHECK_EQ(wifiFlowPoll(&f, 300, WF_SCAN_FAILED, wifiFlowStaUp(&f, true, "new-net", "new-net")),
           WFA_COMMIT);
  // Not connecting, it is the link itself: a scan keeps a link that is up.
  CHECK(wifiFlowStaUp(&f, true, "old-net", "new-net"));
  CHECK(!wifiFlowStaUp(&f, false, "old-net", "new-net"));
  wifiFlowScan(&f, 400, true);
  CHECK(wifiFlowStaUp(&f, true, "", ""));
}
