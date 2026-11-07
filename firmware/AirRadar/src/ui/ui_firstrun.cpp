// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_firstrun.cpp — the guided first run on an erased (or Wi-Fi-less, or
// location-less) panel: Wi-Fi, location, then the optional Web & API password
// and feeder URL, then the main screen.
//
// Every decision -- which step, where Back and Skip go, when the run may end
// -- is logic/first_run, host-tested. This file only shows what it decides,
// reusing the screens settings already has: the Wi-Fi list, the coordinate
// editor and the text editor. uiShow() asks uiFirstRunRefuses() before every
// switch, so no close button or keyboard key can reach the main screen early.
//
// The only object it owns is one caption on lv_layer_top(), "SETUP n OF m",
// beside where every screen's close button sits. Built hidden, change-cached.
// Loop context only, like every ui_* file; the NVS writes it causes are the
// settings screen's own.
#include "ui.h"

// Copy. ASCII only: font_body18 has 0x20-0x7E, 0xB0 and 0xB7, no dash or
// ellipsis. Each is one line in TE_HINT_W (608 px).
static const char* const FR_HINT_PASS =
    "Without one, the web console cannot change network settings.";
static const char* const FR_HINT_FEED =
    "Your tar1090 or readsb receiver. Skip to keep the default.";
static const char* const FR_TITLE_PASS = "WEB & API PASSWORD - USER \"admin\"";

// Left of the 52 px close button at (-24, 22), on its centre line.
static const int FR_CAP_X = -(24 + 52 + 16);
static const int FR_CAP_Y = 40;

static FirstRunStep s_step = FR_OFF;
static lv_obj_t*    s_cap = nullptr;
static bool         s_capOn = false;          // change cache (rule 8)
static int          s_capIdx = 0, s_capCnt = 0;

static FirstRunFacts s_atStart = {false, false, false};   // review C-L1

static FirstRunFacts frNow() {
  return {g_set.wifiSsid.length() > 0,
          firstRunLocationSet(g_set.homeLat, g_set.homeLon),
          g_set.panelPass.length() > 0};
}
// Wi-Fi and the location live; the sequence's shape as the run began.
static FirstRunFacts frFacts() { return firstRunLive(s_atStart, frNow()); }

bool uiLocationSet() { return firstRunLocationSet(g_set.homeLat, g_set.homeLon); }
bool uiFirstRunActive() { return firstRunActive(s_step); }

void uiFirstRunBuild() {
  if (s_cap) return;
  s_cap = lv_label_create(lv_layer_top());
  lv_obj_add_style(s_cap, &st_microlbl, 0);     // tracked: it names the step
  lv_obj_set_style_text_color(s_cap, C_CY_SOFT, 0);
  lv_label_set_text(s_cap, "");
  lv_obj_align(s_cap, LV_ALIGN_TOP_RIGHT, FR_CAP_X, FR_CAP_Y);
  lv_obj_add_flag(s_cap, LV_OBJ_FLAG_HIDDEN);
}

void uiFirstRunSync() {
  int idx = 0, cnt = 0;
  const FirstRunFacts f = frFacts();
  const bool on = firstRunProgress(s_step, f, &idx, &cnt);
  if (s_cap && on && (idx != s_capIdx || cnt != s_capCnt)) {
    char b[20];
    snprintf(b, sizeof(b), "SETUP %d OF %d", idx, cnt);
    lv_label_set_text(s_cap, b);
    s_capIdx = idx;
    s_capCnt = cnt;
  }
  if (s_cap && on != s_capOn) {
    if (on) lv_obj_clear_flag(s_cap, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_cap, LV_OBJ_FLAG_HIDDEN);
    s_capOn = on;
  }
  wifiScreenFirstRun(on, f.wifiStored);
}

// ---- the two optional editors ----
static void frPassBack() { uiFirstRunEvent(FR_PASSWORD, FRE_BACK); }
static void frPassSkip() { uiFirstRunEvent(FR_PASSWORD, FRE_SKIPPED); }
static void frFeedBack() { uiFirstRunEvent(FR_FEEDER, FRE_BACK); }
static void frFeedSkip() { uiFirstRunEvent(FR_FEEDER, FRE_SKIPPED); }
static void showPassword();
static void showFeeder(const char* initial);

static void frPassSave(const char* v) {
  // Rule 14: a blank field is a Skip, never a write. On the settings screen
  // the same editor turns the password OFF for a blank; here that would be a
  // way to clear one by pressing OK. Decided in logic/first_run.
  if (firstRunFieldSkips(FR_PASSWORD, v)) { frPassSkip(); return; }
  if (!settingsApplyPanelPass(v)) { showPassword(); return; }   // toasted; again
  uiFirstRunEvent(FR_PASSWORD, FRE_COMPLETED);
}

static void frFeedSave(const char* v) {
  if (firstRunFieldSkips(FR_FEEDER, v)) { frFeedSkip(); return; }  // keep the stored one
  if (!settingsApplyFeeder(v)) { showFeeder(v); return; }       // keep what was typed
  uiFirstRunEvent(FR_FEEDER, FRE_COMPLETED);
}

static void showPassword() {
  TextEditFlow flow = {frPassBack, frPassSkip, FR_HINT_PASS};
  texteditOpenFlow(FR_TITLE_PASS, "", true, frPassSave, flow);
}

static void showFeeder(const char* initial) {
  const char* credHint = settingsFeederHint();
  TextEditFlow flow = {frFeedBack, frFeedSkip, credHint ? credHint : FR_HINT_FEED};
  texteditOpenFlow("FEEDER URL", initial, false, frFeedSave, flow);
}

// ---- stepping ----
static void showStep(bool rescan) {
  switch (s_step) {
    case FR_WIFI:
      if (rescan) wifiScreenOpen();             // back from location: fresh list
      else uiShow(SCR_WIFI);
      break;
    case FR_LOCATION: uiShow(SCR_COORDS); break;
    case FR_PASSWORD: showPassword(); break;
    case FR_FEEDER: {                           // never the user:pass (S-L4)
      char red[AR_URL_MAX + 1];
      settingsFeederShown(red, sizeof(red));
      showFeeder(red);
      break;
    }
    case FR_DONE:
      s_step = FR_OFF;
      Serial.println("[firstrun] done");
      uiShow(SCR_MAIN);
      uiToast("Setup complete");
      break;
    default: break;
  }
  uiFirstRunSync();                             // texteditOpen may skip uiShow
}

void uiFirstRunEvent(FirstRunStep from, FirstRunEvent ev) {
  const FirstRunStep was = s_step;
  s_step = firstRunNextFrom(s_step, from, ev, frFacts());
  if (s_step == was && from != was) {
    // Late: its step is no longer showing (review C-M1). Nothing to redraw,
    // and redrawing would replace an editor and what was typed in it.
    Serial.printf("[firstrun] event %d from step %d ignored on step %d\n",
                  (int)ev, (int)from, (int)was);
    return;
  }
  if (s_step != was) Serial.printf("[firstrun] step %d -> %d\n", (int)was, (int)s_step);
  showStep(true);
}

void uiFirstRunBegin() {
  s_atStart = frNow();
  s_step = firstRunStart(s_atStart);
  if (!firstRunActive(s_step)) return;
  Serial.printf("[firstrun] start at step %d\n", (int)s_step);
  showStep(true);
}

// An allowlist (review C-L4): the three screens the steps use. Any other
// screen, including one added later, is refused while a step is active.
bool uiFirstRunRefuses(Screen s) {
  return firstRunActive(s_step) &&
         !(s == SCR_WIFI || s == SCR_COORDS || s == SCR_TEXTEDIT);
}

void uiFirstRunReshow() {
  Serial.printf("[firstrun] screen refused, staying on step %d\n", (int)s_step);
  showStep(false);
}
