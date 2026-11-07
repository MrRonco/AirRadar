// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_settings.cpp — behaviour checks of the settings screen and its
// editors (check_settings.h). Moved out of checks.cpp unchanged when it
// reached the 800-line cap.
#include <cstdio>
#include <cstring>
#include <lvgl.h>
#include "Arduino.h"
#include "WiFi.h"
#include "check_settings.h"
#include "check_util.h"
#include "demo_home.h"
#include "../firmware/AirRadar/src/core/state.h"

void harnessAdvanceMs(uint32_t ms);   // fakes.cpp

using namespace chk;

namespace {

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

// Shown, one line and undotted once laid out: LONG_DOT turns a line that
// does not fit EDIT_HINT_W into "...", so unchanged text is text that fits.
bool stripFits(const char* prefix) {
  lv_obj_update_layout(scr(SCR_TEXTEDIT));
  lv_obj_t* l = findLabel(scr(SCR_TEXTEDIT), prefix);
  return l && visible(l) && !strstr(lv_label_get_text(l), "...") &&
         lv_obj_get_height(l) == lv_font_get_line_height(F_UI15);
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

bool checkFeederRun() { return checkFeeder(); }
bool checkRefuseRun() { return checkRefuse(); }
