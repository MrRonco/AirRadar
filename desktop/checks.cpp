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
const char* coordField(int i) {
  lv_obj_t* root = scr(SCR_COORDS);
  int n = 0;
  for (uint32_t k = 0; k < lv_obj_get_child_cnt(root); k++) {
    lv_obj_t* c = lv_obj_get_child(root, k);
    if (lv_obj_check_type(c, &lv_textarea_class) && n++ == i) return lv_textarea_get_text(c);
  }
  return "?";
}

void coordsEnter(const char* lat, const char* lon);   // below
bool refusalHolds(const char* which, const char* typed);   // below

lv_area_t box(lv_obj_t* o) {
  lv_area_t a = {0, 0, -1, -1};
  if (o) lv_obj_get_coords(o, &a);
  return a;
}
bool apart(const lv_area_t& a, const lv_area_t& b) {
  return a.x2 < b.x1 || b.x2 < a.x1 || a.y2 < b.y1 || b.y2 < a.y1;
}
lv_obj_t* parentOf(lv_obj_t* o) { return o ? lv_obj_get_parent(o) : nullptr; }

// Rules 26 and 27: positions whose right answer is arithmetic, not glyphs.
// The field is at x 28, 744 wide, so its last column is 771; SKIP is placed
// flush with it. A hint that does not fit is dotted (LONG_DOT), so an
// unchanged text is a hint that fits. The caption must clear the title on its
// left and the close button on its right.
void checkEditorLayout(const char* hintPrefix) {
  lv_obj_t* root = scr(SCR_TEXTEDIT);
  lv_obj_update_layout(root);
  lv_obj_t* ta = findClass(root, &lv_textarea_class);
  lv_obj_t* skip = parentOf(findLabel(root, "SKIP"));
  lv_obj_t* hint = findLabel(root, hintPrefix);
  lv_obj_t* close = parentOf(findLabel(root, LV_SYMBOL_CLOSE));
  lv_obj_t* title = lv_obj_get_child(root, 1);         // after the close button
  lv_obj_t* cap = findLabel(lv_layer_top(), "SETUP");
  lv_obj_update_layout(lv_layer_top());
  expect(box(ta).x2 == 771 && box(skip).x2 == 771, "SKIP ends at the field's last column, 771");
  expect(hint && !strstr(lv_label_get_text(hint), "..."), "the hint fits on its line");
  expect(apart(box(hint), box(skip)), "the hint clears SKIP");
  expect(box(skip).y2 < box(findClass(root, &lv_keyboard_class)).y1, "SKIP clears the keyboard");
  expect(apart(box(cap), box(close)) && apart(box(cap), box(title)),
         "the caption clears the title and the close button");
  // Review C-L5: both are micro13 labels, so they share a line
  expect(box(cap).y1 == box(title).y1 && box(cap).y2 == box(title).y2,
         "the caption sits on the editor title's line");
}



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

  // Review S-M1. Settings, a working stored network: try another one with a
  // wrong password and close the screen while it is still connecting.
  uiShow(SCR_SETTINGS);
  wifiScreenOpen();
  ticks(2);
  clickLabel(SCR_WIFI, "guest");
  editorEnter("wrong-password");
  expect(WiFi.connecting && WiFi.st != WL_CONNECTED, "a connect to another network is in flight");
  clickLabel(SCR_WIFI, LV_SYMBOL_CLOSE);
  expect(g_screen == SCR_SETTINGS, "close returns to settings");
  tick(AR_WIFI_CONNECT_TIMEOUT_MS + AR_UI_TICK_MS);
  ticks(4);
  expect(WiFi.st == WL_CONNECTED && WiFi.autoRe,
         "the stored network is back after the abandoned attempt, auto-reconnect on");
  expect(g_set.wifiSsid == "harness-net" && g_set.wifiPass == "harness-pass",
         "and nothing stored was touched");

  // Review S-L3. The old link still reads connected right after begin():
  // the wrong password for another network must not be stored on that.
  WiFi.staleLink = true;
  wifiScreenOpen();
  ticks(2);
  clickLabel(SCR_WIFI, "guest");
  editorEnter("wrong-password");
  ticks(4);
  expect(g_set.wifiSsid == "harness-net" && g_set.wifiPass == "harness-pass",
         "a stale 'connected' never stores the picked network's password");
  expect(g_screen == SCR_WIFI, "and the screen is still waiting on the connect");
  WiFi.staleLink = false;
  clickLabel(SCR_WIFI, LV_SYMBOL_CLOSE);
  ticks(2);
  expect(WiFi.st == WL_CONNECTED && WiFi.SSID() == "harness-net",
         "closing goes back to the stored network");
  return s_bad == 0;
}

void lateConnectTo(const char* where);   // below
void hiddenNetwork();                    // below

// Issues 2 and 3. The guided first run on an erased panel, every button.
bool checkFirstRun() {
  erase();
  uiShow(SCR_MAIN);
  uiFirstRunBegin();                   // what setup() calls before the first paint
  ticks(2);
  expect(g_screen == SCR_WIFI, "an erased panel boots to the Wi-Fi list");
  expect(captionIs("SETUP 1 OF 4"), "captioned SETUP 1 OF 4");
  expect(!closeShown(SCR_WIFI), "the list has no close button: nothing is before Wi-Fi");
  expect(!labelShown(SCR_WIFI, "NEXT"), "and no NEXT until a network is stored");
  uiShow(SCR_MAIN);
  expect(g_screen == SCR_WIFI, "the main screen is refused");
  uiShow(SCR_SETTINGS);
  expect(g_screen == SCR_WIFI, "and so is settings");
  // Review C-L4: an allowlist, so a screen added later is refused too
  {
    bool held = true;
    for (int i = 0; i < SCR_COUNT; i++) {
      const Screen s = (Screen)i;
      if (s == SCR_WIFI || s == SCR_COORDS || s == SCR_TEXTEDIT) continue;
      uiShow(s);
      held = held && g_screen == SCR_WIFI;
    }
    expect(held, "every screen but Wi-Fi, location and the editor is refused");
    expect(uiFirstRunRefuses((Screen)SCR_COUNT), "including one that does not exist yet");
  }

  // Issue 2: the keyboard's close key on the password editor
  clickLabel(SCR_WIFI, "harness-net");
  expect(onEditor("wifipass"), "a network opens the password editor");
  keyboardClose(SCR_TEXTEDIT);
  expect(g_screen == SCR_WIFI, "the keyboard's close key goes back to the list");
  clickLabel(SCR_WIFI, "harness-net");
  clickLabel(SCR_TEXTEDIT, LV_SYMBOL_CLOSE);
  expect(g_screen == SCR_WIFI, "and so does the editor's close button");
  expect(g_set.wifiSsid == "", "nothing was stored by either");

  clickLabel(SCR_WIFI, "harness-net");
  editorEnter("harness-pass");
  ticks(2);
  expect(g_screen == SCR_COORDS, "a connect goes on to the location step");
  expect(captionIs("SETUP 2 OF 4"), "captioned SETUP 2 OF 4");
  expect(!strcmp(coordField(0), "") && !strcmp(coordField(1), ""),
         "the fields start empty, not at 0.000000");

  // Back to Wi-Fi and forward again, by both close controls
  clickLabel(SCR_COORDS, LV_SYMBOL_CLOSE);
  ticks(2);
  expect(g_screen == SCR_WIFI, "the location's close goes back to Wi-Fi");
  expect(labelShown(SCR_WIFI, "NEXT") && !closeShown(SCR_WIFI), "which now offers NEXT");
  lv_obj_update_layout(scr(SCR_WIFI));
  expect(apart(box(parentOf(findLabel(scr(SCR_WIFI), "NEXT"))),
               box(parentOf(findLabel(scr(SCR_WIFI), "RESCAN")))), "NEXT clears RESCAN");
  clickLabel(SCR_WIFI, "NEXT");
  expect(g_screen == SCR_COORDS, "NEXT returns to the location step");
  keyboardClose(SCR_COORDS);
  ticks(2);
  expect(g_screen == SCR_WIFI, "the keypad's close key goes back too");
  clickLabel(SCR_WIFI, "NEXT");

  coordsEnter("0", "0");
  expect(g_screen == SCR_COORDS && !uiLocationSet(), "0, 0 is refused");
  uiShow(SCR_MAIN);
  expect(g_screen == SCR_COORDS, "the main screen is still refused");
  coordsEnter("12.5", "-45.25");
  expect(onEditor("password"), "a location goes on to the password step");
  expect(captionIs("SETUP 3 OF 4"), "captioned SETUP 3 OF 4");
  ticks(1);                            // LONG_DOT reads "..." until laid out
  expect(labelShown(SCR_TEXTEDIT, "SKIP") && labelShown(SCR_TEXTEDIT, "Without one"),
         "with SKIP and the reason it matters");
  checkEditorLayout("Without one");

  // Optional steps: back, refusal, blank, skip
  keyboardClose(SCR_TEXTEDIT);
  ticks(1);
  expect(g_screen == SCR_COORDS, "the password step's close goes back to location");
  expect(!strcmp(coordField(0), "12.500000"), "which shows the saved location");
  clickLabel(SCR_COORDS, "SAVE");
  expect(onEditor("password"), "and SAVE goes forward again");
  editorEnter("short");
  expect(onEditor("password") && g_set.panelPass == "", "a 5-character password is refused");
  expect(refusalHolds("password", ""), "in place, with the reason on screen and the field cleared");
  editorEnter("");
  expect(onEditor("feeder") && g_set.panelPass == "", "a blank one is a skip, never a write (rule 14)");
  expect(captionIs("SETUP 4 OF 4"), "captioned SETUP 4 OF 4");
  ticks(1);
  checkEditorLayout("Your tar1090");
  {
    lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
    expect(ta && lv_obj_get_scroll_x(ta) == 0, "the feeder field opens unscrolled, scheme visible");
  }
  clickLabel(SCR_TEXTEDIT, LV_SYMBOL_CLOSE);
  expect(onEditor("password"), "the feeder step's close goes back to the password");
  clickLabel(SCR_TEXTEDIT, "SKIP");
  expect(onEditor("feeder"), "SKIP moves on");
  editorEnter("http://");
  expect(onEditor("feeder") && g_set.feedUrl == AR_DEFAULT_FEED, "an invalid URL is refused");
  expect(refusalHolds("feeder", "http://"), "in place, with the reason on screen");
  clickLabel(SCR_TEXTEDIT, "SKIP");
  ticks(1);
  expect(g_screen == SCR_MAIN && !uiFirstRunActive(), "SKIP on the last step ends at the main screen");
  expect(captionIs(nullptr), "the caption is gone");
  expect(g_set.feedUrl == AR_DEFAULT_FEED, "the default feeder is kept");
  uiShow(SCR_SETTINGS);
  expect(g_screen == SCR_SETTINGS, "and settings opens again");
  expect(closeShown(SCR_WIFI) && !labelShown(SCR_WIFI, "NEXT"),
         "the Wi-Fi screen is back to its settings form");

  // Wi-Fi stored, no location: straight to the location step
  erase();
  g_set.wifiSsid = "harness-net";
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(1);
  expect(g_screen == SCR_COORDS && captionIs("SETUP 2 OF 4"),
         "Wi-Fi but no location starts at the location step");
  coordsEnter("12.5", "-45.25");
  editorEnter("harness-web-pass");
  expect(onEditor("feeder") && g_set.panelPass == "harness-web-pass", "a valid password is stored");
  // Review C-L1: the counter keeps its shape once the password exists
  expect(captionIs("SETUP 4 OF 4"), "the feeder step still reads 4 OF 4");
  keyboardClose(SCR_TEXTEDIT);
  expect(onEditor("password") && captionIs("SETUP 3 OF 4"),
         "and Back goes to the password step just completed");
  editorEnter("");
  expect(onEditor("feeder") && g_set.panelPass == "harness-web-pass",
         "where a blank is a skip that keeps the new password");
  editorEnter("receiver.example:8080/data/aircraft.json");
  ticks(1);
  expect(g_screen == SCR_MAIN, "a valid feeder ends the run");
  expect(g_set.feedUrl == "http://receiver.example:8080/data/aircraft.json", "and is stored with http://");

  // Wi-Fi forgotten on a device with a password: three steps, none replaces it
  g_set.wifiSsid = "";
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(2);
  expect(g_screen == SCR_WIFI && captionIs("SETUP 1 OF 3"), "a forgotten network starts at Wi-Fi, of 3");
  clickLabel(SCR_WIFI, "harness-net");
  editorEnter("harness-pass");
  ticks(2);
  expect(g_screen == SCR_COORDS && !strcmp(coordField(0), "12.500000"),
         "the location step shows the stored location");
  clickLabel(SCR_COORDS, "SAVE");
  expect(onEditor("feeder") && captionIs("SETUP 3 OF 3"), "and the password step is left out");
  editorEnter("");
  ticks(1);
  expect(g_screen == SCR_MAIN && g_set.panelPass == "harness-web-pass", "the stored password survives");

  // An upgraded, configured device: no first run at all
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(1);
  expect(g_screen == SCR_MAIN && !uiFirstRunActive() && captionIs(nullptr),
         "a configured device boots straight to the main screen");

  lateConnectTo("location");
  lateConnectTo("feeder");
  hiddenNetwork();
  return s_bad == 0;
}

// Review C-M1 (code) / S-L2 (security). NEXT pressed while a connect to
// another network is in flight, and that connect succeeding late: the event
// belongs to the Wi-Fi step, so it must not move the step now showing.
void lateConnectTo(const char* where) {
  erase();
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(2);
  clickLabel(SCR_WIFI, "harness-net");
  editorEnter("harness-pass");
  ticks(2);
  coordsEnter("12.5", "-45.25");
  keyboardClose(SCR_TEXTEDIT);                     // password -> location
  ticks(1);
  clickLabel(SCR_COORDS, LV_SYMBOL_CLOSE);         // location -> Wi-Fi
  ticks(2);
  clickLabel(SCR_WIFI, "guest");
  editorEnter("wrong-password");
  expect(WiFi.connecting, "a slow connect to another network is in flight");
  clickLabel(SCR_WIFI, "NEXT");
  expect(g_screen == SCR_COORDS, "NEXT while connecting moves on to the location");
  if (!strcmp(where, "feeder")) {
    clickLabel(SCR_COORDS, "SAVE");
    clickLabel(SCR_TEXTEDIT, "SKIP");
    lv_textarea_set_text(findClass(scr(SCR_TEXTEDIT), &lv_textarea_class),
                         "receiver.example:8080");   // typed, not yet saved
  }
  WiFi.goodPass = "wrong-password";                // the link comes up late
  WiFi.st = WL_CONNECTED;
  WiFi.connecting = false;
  ticks(2);
  if (!strcmp(where, "feeder")) {
    lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
    expect(onEditor("feeder") && ta &&
               !strcmp(lv_textarea_get_text(ta), "receiver.example:8080"),
           "a late connect leaves the feeder step and its typed text alone");
  } else {
    expect(g_screen == SCR_COORDS, "a late connect leaves the location step showing");
  }
  expect(uiFirstRunActive(), "and the run is still on");
}

// Review S-L5 (and the code review's I13). A site whose network does not
// broadcast its name, or a scan that finds nothing: with no close button on
// the first run's Wi-Fi step, that was a dead end. OTHER takes a name.
void hiddenNetwork() {
  erase();
  WiFi.aps = 0;
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(2);
  expect(g_screen == SCR_WIFI && wifiListCount() == 0, "an empty scan, on the first run's Wi-Fi step");
  expect(labelShown(SCR_WIFI, "No networks found"), "says so");
  lv_obj_update_layout(scr(SCR_WIFI));
  lv_obj_t* other = parentOf(findLabel(scr(SCR_WIFI), "OTHER"));
  expect(other && visible(other), "and offers OTHER");
  expect(apart(box(other), box(parentOf(findLabel(scr(SCR_WIFI), "RESCAN")))) &&
             apart(box(other), box(parentOf(findLabel(scr(SCR_WIFI), "NEXT")))) &&
             apart(box(other), box(findLabel(scr(SCR_WIFI), "No networks found"))),
         "clear of RESCAN, NEXT and the message");
  clickLabel(SCR_WIFI, "OTHER");
  expect(onEditor("ssid"), "OTHER opens a network-name editor");
  ticks(1);
  {
    lv_obj_t* h = findLabel(scr(SCR_TEXTEDIT), "For a network");
    expect(h && visible(h) && !strstr(lv_label_get_text(h), "..."), "with its hint on one line");
  }
  editorEnter("");
  expect(onEditor("ssid"), "an empty name is refused");
  editorEnter("a-name-of-thirty-three-characters");
  expect(onEditor("ssid"), "and so is one over 32 bytes");
  keyboardClose(SCR_TEXTEDIT);
  expect(g_screen == SCR_WIFI && uiFirstRunActive(), "its close goes back to the list");
  clickLabel(SCR_WIFI, "OTHER");
  editorEnter("hidden-net");
  expect(onEditor("wifipass"), "a name goes on to the password editor");
  editorEnter("harness-pass");
  ticks(2);
  expect(g_set.wifiSsid == "hidden-net" && g_screen == SCR_COORDS,
         "and connecting to it stores it and moves on to the location");
  WiFi.aps = 5;
}

// --firstrun STEP: walk an erased panel to that step through the real
// handlers, for a screenshot.
bool firstRunTo(const char* step) {
  erase();
  WiFi.aps = strcmp(step, "wifiempty") ? 5 : 0;
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(2);
  if (!strcmp(step, "wifi") || !strcmp(step, "wifiempty")) return g_screen == SCR_WIFI;
  if (!strcmp(step, "ssid")) { clickLabel(SCR_WIFI, "OTHER"); return onEditor("ssid"); }
  clickLabel(SCR_WIFI, "harness-net");
  if (!strcmp(step, "wifipass")) return onEditor("wifipass");
  editorEnter("harness-pass");
  ticks(2);
  if (!strcmp(step, "location")) return g_screen == SCR_COORDS;
  coordsEnter("12.5", "-45.25");
  if (!strcmp(step, "password")) return onEditor("password");
  editorEnter("");
  if (!strcmp(step, "feeder")) return onEditor("feeder");
  return false;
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

// Rule 30 on the panel. The editor accepts 0-9 . - in any order, and
// coordSave() ran atof(), which reads the leading number and drops the
// rest: "12.5.3" was saved as 12.5, "1-2" as 1.
bool checkCoords() {
  const double lat0 = g_set.homeLat, lon0 = g_set.homeLon;
  const char* bad[][2] = {{"12.5.3", "45"}, {"1-2", "45"}, {"12", "45-"},
                          {"-", "45"}, {"12", "."}, {"91", "45"}, {"12", "180.5"}};
  for (const auto& b : bad) {
    g_set.homeLat = lat0;              // each case on its own
    g_set.homeLon = lon0;
    uiShow(SCR_COORDS);
    ticks(1);
    coordsEnter(b[0], b[1]);
    char what[64];
    snprintf(what, sizeof(what), "\"%s\", \"%s\" is refused", b[0], b[1]);
    expect(g_screen == SCR_COORDS && g_set.homeLat == lat0 && g_set.homeLon == lon0, what);
  }
  uiShow(SCR_COORDS);
  ticks(1);
  coordsEnter("12.5", "-45.25");
  expect(g_set.homeLat == 12.5 && g_set.homeLon == -45.25, "a whole number pair is saved");
  expect(g_screen == SCR_SETTINGS, "and the editor returns to settings");
  return s_bad == 0;
}

// Review S-L4. The panel's feeder editors (settings and the first run)
// showed a stored user:pass in plain text, and /screen.bmp is open while no
// password is set. They open on the redacted URL, and saving that unchanged
// keeps the credentials (rule 14).
const char* const kCredFeed =
    "http://harness-user:harness-secret@receiver.example:8080/data/aircraft.json";
bool editorShowsSecret() {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  const char* t = ta ? lv_textarea_get_text(ta) : "harness-secret";
  return strstr(t, "harness-secret") || strstr(t, "harness-user") || strchr(t, '@');
}
const char* editorText() {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  static char b[192];
  snprintf(b, sizeof(b), "%s", ta ? lv_textarea_get_text(ta) : "");
  return b;
}
bool checkFeeder() {
  erase();
  g_set.wifiSsid = "harness-net";
  g_set.homeLat = AR_DEMO_LAT;         // policy demo-home: never a literal home
  g_set.homeLon = AR_DEMO_LON;
  g_set.feedUrl = kCredFeed;
  uiShow(SCR_SETTINGS);
  ticks(1);
  clickLabel(SCR_SETTINGS, "Feeder");
  expect(onEditor("feeder"), "the settings feeder row opens the editor");
  expect(!editorShowsSecret(), "which shows no user:pass");
  ticks(1);
  {
    lv_obj_t* h = findLabel(scr(SCR_TEXTEDIT), "Its user:pass is hidden");
    expect(h && visible(h) && !strstr(lv_label_get_text(h), "..."),
           "and says, on one line, that the credentials are hidden");
  }
  editorEnter(editorText());                       // OK on what it shows
  expect(g_set.feedUrl == kCredFeed, "saving the redacted URL unchanged keeps the credentials");
  clickLabel(SCR_SETTINGS, "Feeder");
  editorEnter("receiver.example:9090/data/aircraft.json");
  expect(g_set.feedUrl == "http://receiver.example:9090/data/aircraft.json",
         "an edited URL is a change, credentials and all");

  // the first run's feeder step: no location yet, a password already set
  erase();
  g_set.wifiSsid = "harness-net";
  g_set.panelPass = "harness-web-pass";
  g_set.feedUrl = kCredFeed;
  uiShow(SCR_MAIN);
  uiFirstRunBegin();
  ticks(1);
  coordsEnter("12.5", "-45.25");
  expect(onEditor("feeder"), "the first run reaches its feeder step");
  expect(!editorShowsSecret(), "which shows no user:pass either");
  editorEnter(editorText());
  ticks(1);
  expect(g_screen == SCR_MAIN && g_set.feedUrl == kCredFeed,
         "OK on the redacted URL ends the run with the credentials kept");
  return s_bad == 0;
}

// The settings keys, measured: a 'Web & API password' key wrapped onto two
// lines in the SYSTEM card with its value beside the first.
// Settings keys are 148 px wide (SET_KEY_W) and LONG_DOT. A label whose
// height is SIZE_CONTENT wraps instead of dotting, so a key that is taller
// than one line is one the dots never reached.
int wrappedKeys(lv_obj_t* o) {
  int n = 0;
  if (lv_obj_check_type(o, &lv_label_class) && lv_obj_get_width(o) == 148 &&
      lv_obj_get_height(o) > lv_font_get_line_height(F_UI15))
    n++;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) n += wrappedKeys(lv_obj_get_child(o, i));
  return n;
}
bool checkKeys() {
  erase();
  g_set.wifiSsid = "harness-net";
  g_set.homeLat = AR_DEMO_LAT;
  g_set.homeLon = AR_DEMO_LON;
  g_wifiUp = true;
  uiShow(SCR_SETTINGS);
  ticks(1);
  lv_obj_t* key = findLabel(scr(SCR_SETTINGS), "Web password");
  lv_obj_update_layout(scr(SCR_SETTINGS));
  expect(key && lv_obj_get_height(key) == lv_font_get_line_height(F_UI15) &&
             !strstr(lv_label_get_text(key), "..."),
         "the Web password key is one line, undotted");
  expect(wrappedKeys(scr(SCR_SETTINGS)) == 0, "no settings key wraps onto a second line");
  return s_bad == 0;
}

// The owner typed a 4-character web password in Settings and the banner
// stayed: the editor named no rule, closed on the refusal, threw the text
// away and said why for 1.8 s. Every settings editor that can refuse now
// states its rule before typing, keeps the editor and what was typed, and
// shows the reason until the next keystroke. The security rules are
// unchanged: 8-64 characters, blank turns the password off.
const char* const kRefused = "Not saved";
bool refusalHolds(const char* which, const char* typed) {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  return onEditor(which) && ta && !strcmp(lv_textarea_get_text(ta), typed) &&
         labelShown(SCR_TEXTEDIT, kRefused);
}
// Shown, one line and undotted once laid out: LONG_DOT turns a line that
// does not fit EDIT_HINT_W into "...", so unchanged text is text that fits.
bool stripFits(const char* prefix) {
  lv_obj_update_layout(scr(SCR_TEXTEDIT));
  lv_obj_t* l = findLabel(scr(SCR_TEXTEDIT), prefix);
  return l && visible(l) && !strstr(lv_label_get_text(l), "...") &&
         lv_obj_get_height(l) == lv_font_get_line_height(F_UI15);
}
void typeKey(char c) {
  lv_obj_t* ta = findClass(scr(SCR_TEXTEDIT), &lv_textarea_class);
  if (ta) lv_textarea_add_char(ta, c);
}
bool checkRefuse() {
  erase();
  g_set.wifiSsid = "harness-net";
  g_set.homeLat = AR_DEMO_LAT;
  g_set.homeLon = AR_DEMO_LON;
  g_wifiUp = true;
  uiShow(SCR_SETTINGS);
  ticks(1);

  clickLabel(SCR_SETTINGS, "Web password");
  ticks(1);
  expect(onEditor("password"), "the row opens the password editor");
  expect(labelShown(SCR_TEXTEDIT, AR_STR(AR_PPASS_MIN) "-" AR_STR(AR_PPASS_MAX) " characters. User name: admin"),
         "which states the rule and the user name before typing");
  expect(stripFits(AR_STR(AR_PPASS_MIN) "-"), "on one line");
  editorEnter("abcd");
  expect(g_set.panelPass == "", "a 4-character password is not stored");
  // Security P1: a refused SECRET is cleared, so no /screen.bmp taken while
  // the console is open shows its length or its last character.
  expect(refusalHolds("password", ""), "the editor stays, clears the masked field and says why");
  expect(stripFits(kRefused), "the reason fits its line");
  expect(!labelShown(SCR_TEXTEDIT, AR_STR(AR_PPASS_MIN) "-"), "the reason takes the rule's place");
  harnessAdvanceMs(5000);
  ticks(4);
  expect(refusalHolds("password", ""), "and is still there 5 s later");
  typeKey('1');
  ticks(1);
  expect(!labelShown(SCR_TEXTEDIT, kRefused) && labelShown(SCR_TEXTEDIT, AR_STR(AR_PPASS_MIN) "-"),
         "the next keystroke clears it and the rule comes back");
  editorEnter("harness-web-pass");
  ticks(1);
  expect(g_screen == SCR_SETTINGS && g_set.panelPass == "harness-web-pass",
         "a valid password is stored and the editor closes");
  clickLabel(SCR_SETTINGS, "Web password");
  editorEnter("");
  ticks(1);
  expect(g_screen == SCR_SETTINGS && g_set.panelPass == "", "a blank one still turns it off");

  // MQTT URI (long-press on Home Assistant)
  g_set.mqttUri = "";
  lv_event_send(parentOf(findLabel(scr(SCR_SETTINGS), "Home Assistant")), LV_EVENT_LONG_PRESSED, nullptr);
  ticks(1);
  expect(onEditor("mqtt") && stripFits("mqtt://host"), "the MQTT editor states its form");
  editorEnter("http://broker.example");
  expect(g_set.mqttUri == "" && refusalHolds("mqtt", "http://broker.example"),
         "an invalid MQTT URI is refused in place");
  editorEnter("mqtt://broker.example:1883");
  ticks(1);
  expect(g_screen == SCR_SETTINGS && g_set.mqttUri == "mqtt://broker.example:1883",
         "a valid one is stored");

  // Feeder URL
  clickLabel(SCR_SETTINGS, "Feeder");
  ticks(1);
  expect(onEditor("feeder") && stripFits("Your tar1090"), "the feeder row opens its editor, with a hint");
  editorEnter("http://");
  expect(g_set.feedUrl == AR_DEFAULT_FEED && refusalHolds("feeder", "http://"),
         "an invalid feeder URL is refused in place");
  keyboardClose(SCR_TEXTEDIT);
  ticks(1);
  expect(g_screen == SCR_SETTINGS, "and the close key still leaves");

  // Wi-Fi password: the console's 63-byte limit, on the panel too
  WiFi.goodPass = "harness-pass";
  wifiScreenOpen();
  ticks(2);
  clickLabel(SCR_WIFI, "harness-net");
  ticks(1);
  expect(onEditor("wifipass") && stripFits("Up to " AR_STR(AR_WIFI_PASS_MAX)),
         "the Wi-Fi password editor states its limit");
  char longPass[AR_WIFI_PASS_MAX + 2];
  memset(longPass, 'p', sizeof(longPass) - 1);
  longPass[sizeof(longPass) - 1] = 0;
  editorEnter(longPass);
  expect(!WiFi.connecting && refusalHolds("wifipass", ""),
         "a 64-character Wi-Fi password is refused before any connect, field cleared");
  keyboardClose(SCR_TEXTEDIT);
  ticks(2);
  return s_bad == 0;
}

}  // namespace

bool runFirstRunTo(const char* step) {
  const bool ok = firstRunTo(step);
  for (int i = 0; i < 6; i++) tick();   // let the toasts expire
  harnessAdvanceMs(2000);
  tick();
  if (!ok) printf("--firstrun %s: did not reach that step\n", step);
  return ok;
}

bool runCheck(const char* name) {
  printf("check %s\n", name);
  s_bad = 0;
  bool ok = false;
  if (!strcmp(name, "wifi")) ok = checkWifi();
  else if (!strcmp(name, "coords")) ok = checkCoords();
  else if (!strcmp(name, "firstrun")) ok = checkFirstRun();
  else if (!strcmp(name, "feeder")) ok = checkFeeder();
  else if (!strcmp(name, "keys")) ok = checkKeys();
  else if (!strcmp(name, "refuse")) ok = checkRefuse();
  else { printf("  unknown check\n"); return false; }
  printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  return ok;
}
