// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_flow.cpp — see wifi_flow.h.
#include "wifi_flow.h"
#include "../config.h"
#include <string.h>

static bool elapsed(uint32_t now, uint32_t since, uint32_t ms) {
  return (uint32_t)(now - since) >= ms;      // wrap-safe
}

void wifiFlowInit(WifiFlow* f) { *f = WifiFlow{WFP_IDLE, 0, 0, 0, false}; }

static uint16_t startScan(WifiFlow* f, uint32_t now, bool staConnected) {
  f->phase = WFP_SCANNING;
  f->t0 = f->lastTry = now;
  f->tries = 1;
  f->resume = false;
  // Not connected means connecting, failing, or idle: stop whichever it is.
  // Stopping an idle station costs nothing; NOT stopping a connecting one is
  // the v7.2.6 bug.
  return (staConnected ? WFA_NONE : WFA_STOP_STA) | WFA_SCAN_UI | WFA_SCAN;
}

uint16_t wifiFlowScan(WifiFlow* f, uint32_t now, bool staConnected) {
  return startScan(f, now, staConnected);
}

uint16_t wifiFlowConnect(WifiFlow* f, uint32_t now) {
  f->phase = WFP_CONNECTING;
  f->t0 = now;
  f->resume = false;
  return WFA_BEGIN;
}

// The scan ended, with a list or without one.
static uint16_t scanEnded(WifiFlow* f, uint16_t outcome) {
  f->phase = WFP_IDLE;
  const uint16_t r = f->resume ? WFA_RESUME : WFA_NONE;
  f->resume = false;
  return outcome | r;
}

static uint16_t pollScan(WifiFlow* f, uint32_t now, int scanState, bool staConnected) {
  if (scanState >= 0) return scanEnded(f, WFA_LIST);
  const bool timedOut = (uint32_t)(now - f->t0) > AR_WIFI_SCAN_TIMEOUT_MS;
  if (scanState == WF_SCAN_FAILED && !timedOut) {
    // Refused, most likely because the stop has not landed yet. Retry, paced,
    // a bounded number of times -- never a scan per loop pass.
    if (f->tries >= AR_WIFI_SCAN_TRIES) return scanEnded(f, WFA_SCAN_FAIL);
    if (!elapsed(now, f->lastTry, AR_WIFI_SCAN_RETRY_MS)) return WFA_NONE;
    f->tries++;
    f->lastTry = now;
    return (staConnected ? WFA_NONE : WFA_STOP_STA) | WFA_SCAN;
  }
  if (timedOut) return scanEnded(f, WFA_SCAN_FAIL);
  return WFA_NONE;
}

uint16_t wifiFlowPoll(WifiFlow* f, uint32_t now, int scanState, bool staConnected) {
  if (f->phase == WFP_SCANNING) return pollScan(f, now, scanState, staConnected);
  if (f->phase != WFP_CONNECTING) return WFA_NONE;
  if (staConnected) {
    f->phase = WFP_IDLE;
    return WFA_COMMIT;
  }
  if ((uint32_t)(now - f->t0) > AR_WIFI_CONNECT_TIMEOUT_MS)
    return WFA_CONN_FAIL | startScan(f, now, false);
  return WFA_NONE;
}

uint16_t wifiFlowLeave(WifiFlow* f, bool staConnected, bool haveStored) {
  if (f->phase == WFP_CONNECTING) {
    // Review S-M1. BEGIN already dropped the stored link for this attempt,
    // so leaving it running meant its timeout later stopped the station with
    // auto-reconnect off, and nothing resumed it. Abandon it now.
    f->phase = WFP_IDLE;
    f->resume = false;
    return WFA_STOP_STA | (haveStored ? WFA_RESUME : WFA_NONE);
  }
  if (staConnected || !haveStored) return WFA_NONE;
  if (f->phase == WFP_SCANNING) {           // a connect now would fight the scan
    f->resume = true;
    return WFA_NONE;
  }
  return WFA_RESUME;
}

bool wifiFlowStaUp(const WifiFlow* f, bool staConnected, const char* staSsid,
                   const char* pickedSsid) {
  if (f->phase != WFP_CONNECTING) return staConnected;
  return staConnected && staSsid && pickedSsid && *pickedSsid &&
         !strcmp(staSsid, pickedSsid);
}

bool wifiFlowOwnsStation(const WifiFlow* f, bool listShown, bool editorShown) {
  return f->phase != WFP_IDLE || listShown || editorShown;
}
