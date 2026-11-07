// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// first_run.h — the guided first run: which step, and where each button goes.
//
// v7.2.6 had no sequence. A freshly erased panel opened the Wi-Fi list, but
// the keyboard's close key and the editor's close button went to settings,
// the list's close went to the main screen, and nothing ever asked for a
// location, so the radar sat at 0,0 until the owner found the setting.
//
// The sequence is Wi-Fi, location, then two optional steps: the Web & API
// password (the console refuses network changes until one exists, and the
// first one can only be set on the panel) and the feeder URL. Close or cancel
// goes BACK one step and never out; the optional steps have an explicit Skip;
// the main screen is unreachable until a network is stored and a location is
// saved. This module decides; ui_firstrun.cpp only executes.
//
// Plain C++17: no Arduino, FreeRTOS or LVGL.
#pragma once
#include <stdint.h>

enum FirstRunStep : uint8_t {
  FR_OFF = 0,     // not in a first run: the ordinary UI
  FR_WIFI,
  FR_LOCATION,
  FR_PASSWORD,    // optional; left out when a password already exists
  FR_FEEDER,      // optional
  FR_DONE,        // the sequence just ended: show the main screen
};

enum FirstRunEvent : uint8_t {
  FRE_COMPLETED,  // the step's own action succeeded (connected, saved)
  FRE_SKIPPED,    // Skip -- honoured on optional steps only
  FRE_BACK,       // close, cancel, or the keyboard's close key
};

// What the device has, read fresh at every decision.
struct FirstRunFacts {
  bool wifiStored;    // an SSID is stored: by the panel only after a connect
                      //  to it succeeded, but also by an upgrade, or by the
                      //  console's /wifi, which stores without connecting
  bool locationSet;   // firstRunLocationSet(lat, lon)
  bool passwordSet;   // a Web & API password exists -- during a run, as it
                      //  began (firstRunLive), so the sequence keeps its shape
};

// 0,0 is the shipped default (AR_DEFAULT_LAT/LON) and open sea in the Gulf
// of Guinea, so it means "never set"; so does anything non-finite or out of
// range. No NVS key is needed, and a v7.2.6 device that had a real location
// is recognised as configured with nothing to migrate. The test is
// homeLocationSet() (logic/validate), which the web console uses too, and a
// static_assert there fails the build if the default ever moves.
bool firstRunLocationSet(double lat, double lon);

// The facts a run decides on (review C-L1): Wi-Fi and the location as they
// are now, the password as it was when the run began. Re-read live, a
// password set at step 3 removed its own step: "SETUP 3 OF 4" was followed
// by "3 OF 3", and Back skipped the step just completed.
FirstRunFacts firstRunLive(const FirstRunFacts& atStart, const FirstRunFacts& now);

// At boot: FR_WIFI with no stored network, else FR_LOCATION with no
// location, else FR_OFF. An upgraded, configured device never sees it.
FirstRunStep firstRunStart(const FirstRunFacts& f);
// Where an event on `cur` leads. FR_OFF and FR_DONE ignore events.
FirstRunStep firstRunNext(FirstRunStep cur, FirstRunEvent ev, const FirstRunFacts& f);
// The same, for an event raised by step `from`. The UI sends every event
// through this: an event from a step that is no longer showing -- a Wi-Fi
// connect that completes after the user pressed NEXT -- changes nothing.
FirstRunStep firstRunNextFrom(FirstRunStep cur, FirstRunStep from, FirstRunEvent ev,
                              const FirstRunFacts& f);

// Rule 14 on the optional steps (review C-L4): an entry that is empty or only
// spaces and tabs is a Skip, never a write -- on the settings screen the same
// password editor turns the password OFF for a blank. Required steps never
// skip.
bool firstRunFieldSkips(FirstRunStep s, const char* entered);

// A first-run step is on screen: main, settings and the picker are refused.
bool firstRunActive(FirstRunStep s);
bool firstRunOptional(FirstRunStep s);
// "SETUP <index> OF <count>": the step's place in the sequence as `f` makes
// it (three steps when a password already exists). False when not active.
bool firstRunProgress(FirstRunStep s, const FirstRunFacts& f, int* index, int* count);
