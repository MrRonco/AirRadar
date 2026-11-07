// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// checks.cpp — behaviour checks that drive the real screens.
//
// ./airradar-ui --check NAME runs one, prints each expectation and exits
// non-zero if any failed. They press the same buttons and send the same
// keyboard events a finger does, through the real ui_*.cpp handlers, against
// the station model in shim/WiFi.h. What they cannot see is the radio: the
// shim is a model of the core, written from its source, so every check here
// has a HIL twin in the work-package report.
#include <cstdio>
#include <cstring>
#include <lvgl.h>
#include "Arduino.h"
#include "WiFi.h"
#include "checks.h"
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

// One UI tick, after `ms` of (virtual) time.
void tick(uint32_t ms = AR_UI_TICK_MS) {
  harnessAdvanceMs(ms);
  uiTick(millis());
  lv_timer_handler();
}
void ticks(int n) { for (int i = 0; i < n; i++) tick(); }

bool visible(lv_obj_t* o) {
  for (; o; o = lv_obj_get_parent(o))
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
  return true;
}

// Depth-first: the first object of `cls`, or the first label whose text
// starts with `prefix`.
lv_obj_t* findClass(lv_obj_t* o, const lv_obj_class_t* cls) {
  if (lv_obj_check_type(o, cls)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (lv_obj_t* r = findClass(lv_obj_get_child(o, i), cls)) return r;
  return nullptr;
}
lv_obj_t* findLabel(lv_obj_t* o, const char* prefix) {
  if (lv_obj_check_type(o, &lv_label_class) &&
      !strncmp(lv_label_get_text(o), prefix, strlen(prefix)))
    return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (lv_obj_t* r = findLabel(lv_obj_get_child(o, i), prefix)) return r;
  return nullptr;
}
lv_obj_t* scr(Screen s) { return uiScreenRoot(s); }

void click(lv_obj_t* o) { if (o) lv_event_send(o, LV_EVENT_CLICKED, nullptr); }
// The button a label sits on.
void clickLabel(Screen s, const char* text) {
  lv_obj_t* l = findLabel(scr(s), text);
  click(l ? lv_obj_get_parent(l) : nullptr);
}

// The networks shown on the Wi-Fi screen: buttons in the list that holds the
// first fixed SSID of the shim.
int wifiListCount() {
  lv_obj_t* l = findLabel(scr(SCR_WIFI), "harness-net");
  if (!l || !visible(l)) return 0;
  return (int)lv_obj_get_child_cnt(lv_obj_get_parent(lv_obj_get_parent(l)));
}
bool wifiScanFailedShown() {
  lv_obj_t* l = findLabel(scr(SCR_WIFI), "Scan failed");
  return l && visible(l);
}

// Type into the open editor and press its keyboard's OK key -- LVGL sends
// that as LV_EVENT_READY to the keyboard, exactly as a tap does.
void editorEnter(const char* text) {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  lv_obj_t* kb = findClass(scr(SCR_TEXTEDIT), &lv_keyboard_class);
  if (!ta || !kb) { expect(false, "the editor has a text area and a keyboard"); return; }
  lv_textarea_set_text(ta, text);
  lv_event_send(kb, LV_EVENT_READY, nullptr);
}

// Issue 1. A freshly erased panel: one wrong password, then RESCAN. v7.2.6
// showed "Scan failed - RESCAN to retry" from then on, until a power cycle.
bool checkWifi() {
  g_set.wifiSsid = "";
  g_set.wifiPass = "";
  g_wifiUp = false;
  WiFi.st = WL_DISCONNECTED;
  WiFi.goodPass = "harness-pass";    // synthetic; the shim's own fixed list

  wifiScreenOpen();
  ticks(2);
  expect(g_screen == SCR_WIFI, "the Wi-Fi screen is open");
  expect(wifiListCount() == 5, "the first scan lists the five networks");

  clickLabel(SCR_WIFI, "harness-net");
  expect(g_screen == SCR_TEXTEDIT, "picking a network opens the password editor");
  editorEnter("wrong-password");
  expect(g_screen == SCR_WIFI && WiFi.connecting, "a wrong password starts a connect");
  tick(AR_WIFI_CONNECT_TIMEOUT_MS + AR_UI_TICK_MS);
  ticks(4);
  expect(!WiFi.connecting, "the connect timeout stops the retrying station");
  expect(wifiListCount() == 5, "the list comes back by itself after the timeout");
  expect(!wifiScanFailedShown(), "and no 'Scan failed'");

  for (int i = 0; i < 3; i++) {
    clickLabel(SCR_WIFI, "RESCAN");
    ticks(2);
  }
  expect(wifiListCount() == 5, "RESCAN still lists the networks");
  expect(WiFi.scansRefused == 0, "no scan was ever refused by the station");

  clickLabel(SCR_WIFI, "harness-net");
  editorEnter("harness-pass");
  ticks(2);
  expect(g_wifiUp && g_set.wifiSsid == "harness-net", "the right password connects and is stored");
  expect(WiFi.autoRe, "auto-reconnect is back on for the stored network (rule 2)");
  return s_bad == 0;
}

}  // namespace

bool runCheck(const char* name) {
  printf("check %s\n", name);
  s_bad = 0;
  bool ok = false;
  if (!strcmp(name, "wifi")) ok = checkWifi();
  else { printf("  unknown check\n"); return false; }
  printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  return ok;
}
