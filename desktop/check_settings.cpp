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

// ---- the four settings tabs (Option B of the redesign proposal) ----
//
// Every pass value here is arithmetic, written down before the build
// (rule 27), and none is read back from the constants the UI uses, so a
// wrong constant cannot agree with itself:
//   tabs      4 x 128 x 52 px at x 184, 312, 440, 568 and y 22 (the close
//             button's row): 24.4 x 9.9 mm. Clear of the title (x < 184)
//             and the close button (x 724).
//   pages     x 24..775, y 84..463 (380 px: the footer is gone). Cards
//             in two 364 px columns at x 24 and 412.
//   rows      a card gives its rows 364 - 2 x 14 - 2 x 1 = 334 px; key 148
//             + value box 178 + 8 = 334, so nothing overflows.
//   switch    at most the page rect plus the tab bar repaints:
//             752 x 380 + 4 x 128 x 52 = 312,384 px; at most 8 areas
//             invalidated (rule 20: LV_INV_BUF_SIZE is 64); re-tapping
//             the open tab 0 px and 0 areas (rule 8).
const char* const kTabs[4] = {"RADAR", "DISPLAY", "NETWORK", "SYSTEM"};
const char* const kCards[4][2] = {{"LOCATION", "FILTERS"}, {"DISPLAY", "LAYERS"},
                                  {"NETWORK", "WEB ACCESS"}, {"SYSTEM", "ABOUT"}};
const int kTabX[4] = {184, 312, 440, 568}, kTabY = 22, kTabW = 128, kTabH = 52;
const int kPageX1 = 24, kPageY1 = 84, kPageX2 = 775, kPageY2 = 463;
const int kColX[2] = {24, 412}, kCardW = 364, kRowW = 334, kValW = 178;
const long kSwitchPxMax = 752L * 380 + 4L * 128 * 52;   // 312,384
const int kSwitchAreasMax = 8;

// A label with exactly this text whose parent satisfies `ok`.
lv_obj_t* labelUnder(lv_obj_t* o, const char* text, bool (*ok)(lv_obj_t*)) {
  if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), text) &&
      ok(lv_obj_get_parent(o)))
    return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (lv_obj_t* r = labelUnder(lv_obj_get_child(o, i), text, ok)) return r;
  return nullptr;
}
bool isTab(lv_obj_t* p) {
  return lv_obj_get_width(p) == kTabW && lv_obj_get_height(p) == kTabH;
}
bool isCard(lv_obj_t* p) {
  return lv_obj_get_width(p) == kCardW && lv_obj_get_style_bg_opa(p, 0) == LV_OPA_COVER;
}
lv_obj_t* tab(int i) { return parentOf(labelUnder(scr(SCR_SETTINGS), kTabs[i], isTab)); }
lv_obj_t* card(const char* title) {
  return parentOf(labelUnder(scr(SCR_SETTINGS), title, isCard));
}
int s_tabTarget = 0;
void tapTarget() { click(tab(s_tabTarget)); }
// The tab's form mark: a child that is not its label, shown only when selected.
lv_obj_t* tabMark(lv_obj_t* t) {
  for (uint32_t i = 0; t && i < lv_obj_get_child_cnt(t); i++)
    if (!lv_obj_check_type(lv_obj_get_child(t, i), &lv_label_class)) return lv_obj_get_child(t, i);
  return nullptr;
}
// Every row of every card: children no wider than the row's content box.
int overflowingRows(lv_obj_t* o) {
  int n = 0;
  if (lv_obj_get_height(o) == 44 && isCard(lv_obj_get_parent(o))) {
    int need = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) need += lv_obj_get_width(lv_obj_get_child(o, i));
    if (need > lv_obj_get_content_width(o)) {
      n++;
      printf("        overflows by %d: %s\n", need - (int)lv_obj_get_content_width(o),
             lv_label_get_text(lv_obj_get_child(o, 0)));
    }
  }
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) n += overflowingRows(lv_obj_get_child(o, i));
  return n;
}
bool anyScrolls(lv_obj_t* o) {
  if (lv_obj_get_scroll_bottom(o) > 0 && lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) &&
      !lv_obj_check_type(o, &lv_label_class))
    return true;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++)
    if (anyScrolls(lv_obj_get_child(o, i))) return true;
  return false;
}
// What the settings root shows below the pages: the old footer lived there.
int shownBelowPages(lv_obj_t* root) {
  int n = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(root); i++) {
    lv_obj_t* c = lv_obj_get_child(root, i);
    if (visible(c) && box(c).y2 > kPageY2) n++;     // reaches below the pages
  }
  return n;
}
const char* rowValue(lv_obj_t* cardObj, const char* key) {
  for (uint32_t i = 0; cardObj && i < lv_obj_get_child_cnt(cardObj); i++) {
    lv_obj_t* r = lv_obj_get_child(cardObj, i);
    if (lv_obj_get_child_cnt(r) < 2) continue;
    lv_obj_t* k = lv_obj_get_child(r, 0);
    if (!lv_obj_check_type(k, &lv_label_class) || strcmp(lv_label_get_text(k), key)) continue;
    lv_obj_t* v = lv_obj_get_child(r, 1);
    if (lv_obj_check_type(v, &lv_label_class)) return lv_label_get_text(v);
    if (lv_obj_get_child_cnt(v) && lv_obj_check_type(lv_obj_get_child(v, 0), &lv_label_class))
      return lv_label_get_text(lv_obj_get_child(v, 0));
  }
  return "";
}

void checkTabGeometry() {
  lv_obj_t* root = scr(SCR_SETTINGS);
  lv_obj_update_layout(root);
  bool shape = true;
  for (int i = 0; i < 4; i++) {
    const lv_area_t a = box(tab(i));
    if (!tab(i) || a.x1 != kTabX[i] || a.y1 != kTabY || a.x2 - a.x1 + 1 != kTabW ||
        a.y2 - a.y1 + 1 != kTabH) shape = false;
  }
  expect(shape, "four tabs, 128 x 52 px, at x 184/312/440/568, y 22");
  lv_obj_t* close = parentOf(findLabel(root, LV_SYMBOL_CLOSE));
  lv_obj_t* title = findLabel(root, "SETTINGS");
  expect(tab(0) && apart(box(title), box(tab(0))) && apart(box(tab(3)), box(close)),
         "the tabs clear the title and the close button");
}

void checkTabPage(int i) {
  lv_obj_t* root = scr(SCR_SETTINGS);
  click(tab(i));
  tick();
  lv_obj_update_layout(root);
  char what[96];
  bool cards = true, fits = true, others = true;
  for (int c = 0; c < 2; c++) {
    lv_obj_t* k = card(kCards[i][c]);
    const lv_area_t a = box(k);
    if (!k || !visible(k)) cards = false;
    if (!k || a.x1 != kColX[c] || a.y1 < kPageY1 || a.y2 > kPageY2) fits = false;
  }
  for (int j = 0; j < 4; j++)
    for (int c = 0; j != i && c < 2; c++) {
      lv_obj_t* k = card(kCards[j][c]);
      if (k && visible(k)) others = false;
    }
  snprintf(what, sizeof(what), "%s shows %s | %s", kTabs[i], kCards[i][0], kCards[i][1]);
  expect(cards, what);
  snprintf(what, sizeof(what), "%s: both cards inside x 24..775, y 84..463", kTabs[i]);
  expect(fits, what);
  snprintf(what, sizeof(what), "%s: no other tab's card is shown", kTabs[i]);
  expect(others, what);
  snprintf(what, sizeof(what), "%s: nothing scrolls", kTabs[i]);
  expect(!anyScrolls(root), what);
  lv_obj_t* m = tabMark(tab(i));
  bool marks = m && visible(m);
  for (int j = 0; j < 4; j++)
    if (j != i && tabMark(tab(j)) && visible(tabMark(tab(j)))) marks = false;
  bool hue = false;
  if (tab(i) && tab((i + 1) % 4)) {
    const lv_color_t on = lv_obj_get_style_text_color(lv_obj_get_child(tab(i), 0), 0);
    const lv_color_t off = lv_obj_get_style_text_color(lv_obj_get_child(tab((i + 1) % 4), 0), 0);
    hue = on.full != off.full;
  }
  snprintf(what, sizeof(what), "%s is marked by form (its bar alone) and by colour", kTabs[i]);
  expect(marks && hue, what);
}

void checkTabSwitchCost() {
  long worst = 0;
  int worstAreas = 0;
  s_tabTarget = 0;
  click(tab(0));
  tick();
  for (int i = 1; i <= 4; i++) {
    s_tabTarget = i % 4;
    int areas = 0;
    lv_area_t bb;
    const long px = harnessFlushOf(tapTarget, &bb, &areas);
    printf("        to %s: %ld px, %d areas, bbox %d,%d-%d,%d\n", kTabs[s_tabTarget], px, areas,
           bb.x1, bb.y1, bb.x2, bb.y2);
    if (px > worst) worst = px;
    if (areas > worstAreas) worstAreas = areas;
  }
  char what[96];
  snprintf(what, sizeof(what), "a tab switch repaints at most 312,384 px (worst %ld)", worst);
  expect(worst > 0 && worst <= kSwitchPxMax, what);
  snprintf(what, sizeof(what), "and invalidates at most 8 areas (worst %d)", worstAreas);
  expect(worstAreas > 0 && worstAreas <= kSwitchAreasMax, what);
  int areas = -1;
  const long again = harnessFlushOf(tapTarget, nullptr, &areas);
  expect(again == 0 && areas == 0, "re-tapping the open tab costs 0 px and 0 areas (rule 8)");
}

// The base map's whole credit, moved off the panel's scope into ABOUT. Pass
// values, worked out before the build (rule 27): the card gives its children
// 334 px (rule 26), 41 micro13 columns, so the 78-character copyrightText
// wraps at a word to 37 + 40 columns -- exactly two 13 px lines, 26 px -- and
// its licence line is one, 13 px. Both end inside the card's content box.
// The label must WRAP: LONG_DOT would rewrite the text to fit, and a height
// that is not a whole number of lines means LVGL clipped one.
const int kMicroLineH = 13;
const int kCardPadH = 14, kCardPadV = 10, kCardBorder = 1;
void checkAboutLine(lv_obj_t* about, const char* text, int lines, const char* what) {
  lv_obj_t* l = labelUnder(about, text, [](lv_obj_t*) { return true; });
  char msg[128];
  if (!l) {
    snprintf(msg, sizeof(msg), "ABOUT carries %s", what);
    expect(false, msg);
    return;
  }
  const lv_area_t a = box(l), c = box(about);
  const int h = a.y2 - a.y1 + 1;
  printf("        %s: %d,%d-%d,%d, %d px high in a card ending at row %d\n", what, a.x1, a.y1,
         a.x2, a.y2, h, c.y2);
  snprintf(msg, sizeof(msg), "ABOUT: %s is %d whole line(s), %d px, wrapped not dotted", what,
           lines, lines * kMicroLineH);
  expect(h == lines * kMicroLineH && lv_label_get_long_mode(l) == LV_LABEL_LONG_WRAP &&
             !strcmp(lv_label_get_text(l), text),
         msg);
  snprintf(msg, sizeof(msg), "ABOUT: %s is inside the card's content box", what);
  expect(a.x1 >= c.x1 + kCardBorder + kCardPadH && a.x2 <= c.x2 - kCardBorder - kCardPadH &&
             a.y2 <= c.y2 - kCardBorder - kCardPadV,
         msg);
}
void checkAboutCredit() {
  lv_obj_t* about = card("ABOUT");
  lv_obj_update_layout(scr(SCR_SETTINGS));
  checkAboutLine(about, AR_TILE_ATTRIB_FULL, 2, "the base map's whole credit");
  checkAboutLine(about, AR_TILE_DATA_LICENCE, 1, "the OpenStreetMap licence");
  expect(about && box(about).y2 <= kPageY2, "ABOUT still ends inside the page (row 463)");
}

bool checkTabs() {
  erase();
  g_set.wifiSsid = "harness-net";
  g_set.homeLat = AR_DEMO_LAT;
  g_set.homeLon = AR_DEMO_LON;
  g_set.panelPass = "harness-web-pass";
  g_wifiUp = true;
  uiShow(SCR_SETTINGS);
  ticks(2);
  lv_obj_t* root = scr(SCR_SETTINGS);
  checkTabGeometry();
  expect(card("LOCATION") && visible(card("LOCATION")) && tabMark(tab(0)) && visible(tabMark(tab(0))),
         "settings opens on RADAR at boot");
  for (int i = 0; i < 4; i++) checkTabPage(i);
  expect(overflowingRows(root) == 0, "no row overflows its card (334 px)");
  expect(shownBelowPages(root) == 0, "nothing below the pages: the footer is gone");

  // The footer's contents, moved
  click(tab(2));
  tick();
  expect(!strcmp(rowValue(card("WEB ACCESS"), "Address"), "http://192.0.2.47"),
         "WEB ACCESS shows the device address (the shim's 192.0.2.47)");
  expect(!strcmp(rowValue(card("WEB ACCESS"), "Web password"), "set"),
         "beside the Web password row");
  {
    lv_obj_t* v = labelUnder(root, "http://192.0.2.47", [](lv_obj_t*) { return true; });
    const lv_coord_t worstW = lv_txt_get_width("http://255.255.255.255", 22, F_MONO13, 0,
                                               LV_TEXT_FLAG_NONE);
    expect(v && lv_obj_get_width(v) == kValW && worstW <= kValW,
           "the widest address, http://255.255.255.255, fits the 178 px value");
  }
  click(tab(3));
  tick();
  expect(!strcmp(rowValue(card("ABOUT"), "Version"), "v" AR_VERSION) &&
             !strcmp(rowValue(card("ABOUT"), "Name"), "airradar.local") &&
             !strcmp(rowValue(card("ABOUT"), "GitHub"), "MrRonco/AirRadar") &&
             !strcmp(rowValue(card("ABOUT"), "Made by"), "Franco Raso"),
         "ABOUT: version, name, GitHub and author, undotted");
  checkAboutCredit();

  checkTabSwitchCost();

  // The tab is kept within the boot: closing and reopening, and an editor
  // returning, land where they left (ui_nav's uiShow has no "from").
  click(tab(2));
  tick();
  uiShow(SCR_MAIN);
  ticks(1);
  uiShow(SCR_SETTINGS);
  ticks(1);
  expect(visible(card("NETWORK")) && !visible(card("LOCATION")),
         "reopened, settings is still on NETWORK");
  clickLabel(SCR_SETTINGS, "Feeder");
  keyboardClose(SCR_TEXTEDIT);
  ticks(1);
  expect(g_screen == SCR_SETTINGS && visible(card("NETWORK")) && !visible(card("LOCATION")),
         "and an editor opened from NETWORK returns to NETWORK");
  return s_bad == 0;
}

// The banner names the screen and the tab, and every glyph is in its font:
// U+00B7 and U+203A are in font_micro13's ranges, not in every face's.
bool checkBanner() {
  g_set.panelPass = "";
  uiShow(SCR_MAIN);
  ticks(2);
  lv_obj_t* b = findLabel(scr(SCR_MAIN), "WEB CONSOLE OPEN");
  const char* want = "WEB CONSOLE OPEN \xC2\xB7 SETTINGS \xE2\x80\xBA NETWORK";
  expect(b && visible(b), "with no password the banner shows");
  expect(b && !strcmp(lv_label_get_text(b), want), "and reads WEB CONSOLE OPEN · SETTINGS › NETWORK");
  bool all = b != nullptr;
  if (b) {
    const lv_font_t* f = lv_obj_get_style_text_font(b, 0);
    const char* t = lv_label_get_text(b);
    uint32_t i = 0;
    while (t[i]) {
      const uint32_t cp = _lv_txt_encoded_next(t, &i);
      lv_font_glyph_dsc_t g;
      if (!lv_font_get_glyph_dsc(f, &g, cp, 0)) {
        printf("        no glyph U+%04X\n", (unsigned)cp);
        all = false;
      }
    }
  }
  expect(all, "every glyph of it exists in the banner's font");
  return s_bad == 0;
}

}  // namespace

bool checkFeederRun() { return checkFeeder(); }
bool checkRefuseRun() { return checkRefuse(); }
bool checkTabsRun() { return checkTabs(); }
bool checkBannerRun() { return checkBanner(); }
