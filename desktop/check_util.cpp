// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_util.cpp — what every behaviour check drives the screens with
// (check_util.h). Moved out of checks.cpp unchanged when it reached the
// 800-line cap.
#include <cstdio>
#include <cstring>
#include <lvgl.h>
#include "Arduino.h"
#include "WiFi.h"
#include "check_util.h"
#include "../firmware/AirRadar/src/core/state.h"

void harnessAdvanceMs(uint32_t ms);   // fakes.cpp

namespace chk {

int s_bad = 0;
void expect(bool ok, const char* what) {
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) s_bad++;
}

// One UI tick, after `ms` of (virtual) time.
void tick(uint32_t ms) {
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

// Type into the open editor and press its keyboard's OK key -- LVGL sends
// that as LV_EVENT_READY to the keyboard, exactly as a tap does.
void editorEnter(const char* text) {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  lv_obj_t* kb = findClass(scr(SCR_TEXTEDIT), &lv_keyboard_class);
  if (!ta || !kb) { expect(false, "the editor has a text area and a keyboard"); return; }
  lv_textarea_set_text(ta, text);
  lv_event_send(kb, LV_EVENT_READY, nullptr);
}

// The keyboard's lower-left key: LV_SYMBOL_KEYBOARD, sent as LV_EVENT_CANCEL.
void keyboardClose(Screen s) {
  lv_obj_t* kb = findClass(scr(s), &lv_keyboard_class);
  if (kb) lv_event_send(kb, LV_EVENT_CANCEL, nullptr);
  else expect(false, "the screen has a keyboard");
}
// Every overlay screen's close button carries LV_SYMBOL_CLOSE.
bool closeShown(Screen s) {
  lv_obj_t* l = findLabel(scr(s), LV_SYMBOL_CLOSE);
  return l && visible(l);
}
bool labelShown(Screen s, const char* prefix) {
  lv_obj_t* l = findLabel(scr(s), prefix);
  return l && visible(l);
}
bool captionIs(const char* text) {
  lv_obj_t* l = findLabel(lv_layer_top(), "SETUP");
  return text ? (l && visible(l) && !strcmp(lv_label_get_text(l), text))
              : (!l || !visible(l));
}
// Which editor is open, by its title.
const char* editorTitle() {
  if (labelShown(SCR_TEXTEDIT, "NETWORK NAME")) return "ssid";
  if (labelShown(SCR_TEXTEDIT, "WEB & API PASSWORD")) return "password";
  if (labelShown(SCR_TEXTEDIT, "FEEDER URL")) return "feeder";
  if (labelShown(SCR_TEXTEDIT, "MQTT URI")) return "mqtt";
  if (labelShown(SCR_TEXTEDIT, "PASSWORD")) return "wifipass";
  return "?";
}
bool onEditor(const char* which) {
  return g_screen == SCR_TEXTEDIT && !strcmp(editorTitle(), which);
}

lv_area_t box(lv_obj_t* o) {
  lv_area_t a = {0, 0, -1, -1};
  if (o) lv_obj_get_coords(o, &a);
  return a;
}
bool apart(const lv_area_t& a, const lv_area_t& b) {
  return a.x2 < b.x1 || b.x2 < a.x1 || a.y2 < b.y1 || b.y2 < a.y1;
}
lv_obj_t* parentOf(lv_obj_t* o) { return o ? lv_obj_get_parent(o) : nullptr; }

// What a device has after an erase: nothing. The shim's network accepts only
// the harness password, so the run has to go through a real connect.
void erase() {
  g_set.wifiSsid = "";
  g_set.wifiPass = "";
  g_set.panelPass = "";
  g_set.homeLat = AR_DEFAULT_LAT;
  g_set.homeLon = AR_DEFAULT_LON;
  g_set.feedUrl = AR_DEFAULT_FEED;
  g_wifiUp = false;
  WiFi.st = WL_DISCONNECTED;
  WiFi.connecting = false;
  WiFi.goodPass = "harness-pass";
}

// The two coordinate fields, latitude first (creation order).
void coordsEnter(const char* lat, const char* lon) {
  lv_obj_t* root = scr(SCR_COORDS);
  lv_obj_t* tas[2] = {nullptr, nullptr};
  int n = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(root) && n < 2; i++) {
    lv_obj_t* c = lv_obj_get_child(root, i);
    if (lv_obj_check_type(c, &lv_textarea_class)) tas[n++] = c;
  }
  if (n < 2) { expect(false, "the location screen has two fields"); return; }
  lv_textarea_set_text(tas[0], lat);
  lv_textarea_set_text(tas[1], lon);
  clickLabel(SCR_COORDS, "SAVE");
}

const char* editorText() {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  static char b[192];
  snprintf(b, sizeof(b), "%s", ta ? lv_textarea_get_text(ta) : "");
  return b;
}

// The owner typed a 4-character web password in Settings and the banner
// stayed: the editor named no rule, closed on the refusal, threw the text
// away and said why for 1.8 s. Every settings editor that can refuse now
// states its rule before typing, keeps the editor and what was typed, and
// shows the reason until the next keystroke. The security rules are
// unchanged: 8-64 characters, blank turns the password off.
extern const char* const kRefused;
const char* const kRefused = "Not saved";
bool refusalHolds(const char* which, const char* typed) {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  return onEditor(which) && ta && !strcmp(lv_textarea_get_text(ta), typed) &&
         labelShown(SCR_TEXTEDIT, kRefused);
}
void typeKey(char c) {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  if (ta) lv_textarea_add_char(ta, c);
}

}  // namespace chk
