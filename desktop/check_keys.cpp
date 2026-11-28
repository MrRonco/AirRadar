// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_keys.cpp — `--check keys`: every settings key fits its line.
//
// Its own file because checks.cpp reached the 800-line cap; like
// check_credit.cpp it carries the few helpers it needs.
#include "check_keys.h"
#include <cstdio>
#include <cstring>
#include <lvgl.h>
#include "Arduino.h"
#include "demo_home.h"
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/core/state.h"
#include "../firmware/AirRadar/src/ui/ui.h"

void harnessAdvanceMs(uint32_t ms);   // fakes.cpp

namespace {

int s_bad = 0;
void expect(bool ok, const char* what) {
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) s_bad++;
}
void tick() {
  harnessAdvanceMs(AR_UI_TICK_MS);
  uiTick(millis());
  lv_timer_handler();
}
lv_obj_t* findLabel(lv_obj_t* o, const char* prefix) {
  if (lv_obj_check_type(o, &lv_label_class) &&
      !strncmp(lv_label_get_text(o), prefix, strlen(prefix)))
    return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (lv_obj_t* r = findLabel(lv_obj_get_child(o, i), prefix)) return r;
  return nullptr;
}

// The settings keys, measured: a 'Web & API password' key wrapped onto two
// lines in the SYSTEM card with its value beside the first.
// Every settings key is SET_KEY_W wide and one line high, LONG_DOT. A key
// that does not fit is cut to "..." once laid out (code review L1); one
// whose height is SIZE_CONTENT wraps instead. The scan counts the keys it
// saw, so a key width it no longer recognises cannot pass as "no defects"
// (code review L4).
struct KeyScan { int keys, dotted, wrapped; };
void scanKeys(lv_obj_t* o, KeyScan* k) {
  if (lv_obj_check_type(o, &lv_label_class) && lv_obj_get_width(o) == SET_KEY_W) {
    const char* t = lv_label_get_text(o);
    const size_t n = strlen(t);
    k->keys++;
    if (n >= 3 && !strcmp(t + n - 3, "...")) {
      k->dotted++;
      printf("        dotted: %s\n", t);
    }
    if (lv_obj_get_height(o) > lv_font_get_line_height(F_UI15)) k->wrapped++;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) scanKeys(lv_obj_get_child(o, i), k);
}
// The rows settingsBuild() makes with mkRow: 3 LOCATION, 6 DISPLAY,
// 3 LAYERS, 3 FILTERS, 4 NETWORK, 1 SYSTEM (Reboot), 2 WEB ACCESS
// (Web password, Address) and 4 ABOUT (Version, Name, GitHub, Made by).
// Counted from the design, before the build.
const int kSettingsKeys = 26;
}  // namespace

bool checkKeys() {
  s_bad = 0;
  g_set.wifiSsid = "harness-net";
  g_set.homeLat = AR_DEMO_LAT;
  g_set.homeLon = AR_DEMO_LON;
  g_wifiUp = true;
  uiShow(SCR_SETTINGS);
  tick();
  lv_obj_t* key = findLabel(uiScreenRoot(SCR_SETTINGS), "Web password");
  lv_obj_update_layout(uiScreenRoot(SCR_SETTINGS));
  expect(key && lv_obj_get_height(key) == lv_font_get_line_height(F_UI15) &&
             !strstr(lv_label_get_text(key), "..."),
         "the Web password key is one line, undotted");
  KeyScan k = {0, 0, 0};
  scanKeys(uiScreenRoot(SCR_SETTINGS), &k);
  expect(k.keys == kSettingsKeys, "the scan finds all 26 settings keys at SET_KEY_W");
  expect(k.dotted == 0, "no settings key is cut to \"...\"");
  expect(k.wrapped == 0, "no settings key wraps onto a second line");
  return s_bad == 0;
}
