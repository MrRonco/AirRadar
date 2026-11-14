// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_flow.h — the touchscreen's Wi-Fi scan and connect state machine.
//
// v7.2.6 bug: one wrong password and RESCAN never worked again until a power
// cycle. The core's station keeps auto-reconnecting with the bad credentials
// (STA.cpp: a 4-way handshake timeout is a "reconnectable" reason, and
// auto-reconnect defaults on), esp_wifi_scan_start() refuses while the
// station is connecting (esp_wifi.h: ESP_ERR_WIFI_STATE), and so every scan
// the screen started failed at once. The fix is ordering: stop the connect
// attempt, THEN scan. This module decides what happens and in which order;
// ui_settings.cpp only executes it.
//
// Plain C++17: no Arduino, FreeRTOS or LVGL. Times are millis() values and
// every comparison is wrap-safe.
#pragma once
#include <stdint.h>

// scanComplete()'s two negative answers, as the core defines them
// (WiFiType.h). ui_settings.cpp static_asserts that they still agree.
#define WF_SCAN_RUNNING (-1)
#define WF_SCAN_FAILED  (-2)

enum WifiFlowPhase : uint8_t { WFP_IDLE, WFP_SCANNING, WFP_CONNECTING };

struct WifiFlow {
  WifiFlowPhase phase;
  uint32_t t0;        // when the current scan or connect began
  uint32_t lastTry;   // when the last scan was started (retry pacing)
  uint8_t  tries;     // scans started for the current request
  bool     resume;    // the screen was left mid-scan: resume afterwards
};

// What the screen must do. A call may return several; the executor runs them
// in exactly this bit order, and the order is the fix: STOP before SCAN.
enum : uint16_t {
  WFA_NONE      = 0,
  WFA_STOP_STA  = 1u << 0,  // auto-reconnect off, then disconnect. Never erases
                            //  anything: the app's own stored SSID/pass stay.
  WFA_CONN_FAIL = 1u << 1,  // toast "Connection failed"
  WFA_SCAN_UI   = 1u << 2,  // clear the list, show "Scanning..."
  WFA_SCAN      = 1u << 3,  // drop old results, start an async scan
  WFA_LIST      = 1u << 4,  // build the list from the finished scan
  WFA_SCAN_FAIL = 1u << 5,  // "Scan failed - RESCAN to retry"
  WFA_BEGIN     = 1u << 6,  // auto-reconnect on, connect to the picked network
  WFA_COMMIT    = 1u << 7,  // connected: store the credentials, start services
  WFA_RESUME    = 1u << 8,  // auto-reconnect on, reconnect to the STORED network
};

void wifiFlowInit(WifiFlow* f);
// The user opened the screen or pressed RESCAN. A station that is up keeps
// its link (a scan works while associated); anything else is stopped first.
uint16_t wifiFlowScan(WifiFlow* f, uint32_t now, bool staConnected);
// The user entered a password for the picked network.
uint16_t wifiFlowConnect(WifiFlow* f, uint32_t now);
// Every UI tick. `scanState` is scanComplete(): a count, WF_SCAN_RUNNING or
// WF_SCAN_FAILED.
uint16_t wifiFlowPoll(WifiFlow* f, uint32_t now, int scanState, bool staConnected);
// The user left the screen without connecting anywhere (close, or first-run
// NEXT). A stopped station would otherwise stay stopped until a reboot, so
// the stored network is resumed -- after the scan, if one is still running.
// A connect still in flight is abandoned (STOP_STA, then RESUME when a
// network is stored): leaving is never a way to store a network, and an
// attempt left running would end in a stopped station (review S-M1).
uint16_t wifiFlowLeave(WifiFlow* f, bool staConnected, bool haveStored);

// The `staConnected` that wifiFlowPoll() is given. While a connect is in
// flight, up means associated with the PICKED network (`staSsid` is the AP
// record, WiFi.SSID()), not merely WL_CONNECTED: the old link can still read
// connected on the first poll after begin(), and committing on that stored
// the new network's unverified password over the working one (review S-L3).
// Otherwise it is the link itself.
bool wifiFlowStaUp(const WifiFlow* f, bool staConnected, const char* staSsid,
                   const char* pickedSsid);

// Rule 43: the flow owns the station, and the app's own rejoin
// (logic/wifi_rejoin) holds off, while a scan or a connect is in flight --
// whatever is on screen, since leaving mid-scan defers the resume to the
// scan's end -- or while its list (`listShown`) or its own password or
// network-name editor (`editorShown`) is up: the list may have stopped the
// station to scan, and the editor is part of a connect the user is choosing.
bool wifiFlowOwnsStation(const WifiFlow* f, bool listShown, bool editorShown);
