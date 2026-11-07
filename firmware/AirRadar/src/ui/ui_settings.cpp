// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_settings.cpp — settings screen, Wi-Fi provisioning, coordinate editor,
// generic text editor, toast + async flows (settingsPoll).
#include <WiFi.h>
#include "ui.h"
#include "../core/units.h"
#include "../core/timezones.h"
#include "../core/tracks.h"
#include "../net/feeder.h"
#include "../net/enrich.h"
#include "../net/maptiles.h"
#include "../svc/web.h"
#include "../svc/mqtt.h"
#include "../logic/validate.h"
#include "../logic/wifi_flow.h"
#include "../hal/hal_display.h"

// ============================================================
//  File-local state
// ============================================================
static lv_obj_t* s_toast = nullptr;
static uint32_t  s_toastHideAt = 0;

// value labels / switches that settingsRefresh() re-reads
static lv_obj_t *s_vCoords, *s_vRange, *s_vNight, *s_vAlt, *s_vWatch,
                *s_vWifi, *s_vIpMode, *s_vFeed, *s_vPPass,
                *s_vUnits, *s_vTz;
static lv_obj_t *s_swLabels, *s_swNight, *s_swWx, *s_sw24h,
                *s_swIss, *s_swLogo, *s_swMap, *s_swMqtt;
static lv_obj_t *s_favBtn[AR_MAX_FAVS];
static lv_obj_t *s_chip[4];   // AIRLINER LIGHT HELI MIL
static lv_obj_t *s_footIp;

// Wi-Fi flow: decided by logic/wifi_flow, executed by wifiRun()
static WifiFlow s_wf = {WFP_IDLE, 0, 0, 0, false};
static String   s_pendSsid, s_pendPass;
static lv_obj_t* s_wifiList = nullptr;     // container for scan results
static lv_obj_t* s_wifiMsg  = nullptr;     // "Scanning..." / "Connecting..."
static lv_obj_t* s_wifiClose = nullptr;    // hidden during the first run
static lv_obj_t* s_wifiNext  = nullptr;    // first run only, once a network is stored
static bool      s_wifiFrClose = false, s_wifiFrNext = false;   // change cache

// text editor. Hint copy is ASCII only (font_body18: 0x20-0x7E, 0xB0, 0xB7)
// and one line in EDIT_HINT_W (608 px); checks.cpp tests that it fits.
static const char* const SET_HINT_PPASS =
    AR_STR(AR_PPASS_MIN) "-" AR_STR(AR_PPASS_MAX) " characters. User name: admin. Blank turns it off.";
static const char* const SET_HINT_MQTT = "mqtt://host[:port]. Blank clears it.";
static const char* const SET_HINT_FEED =
    "Your tar1090 or readsb receiver. A bare host gets http://";
static const char* const SET_HINT_WIFIPASS =
    "Up to " AR_STR(AR_WIFI_PASS_MAX) " characters. Case matters.";
static lv_obj_t* s_teTitle = nullptr;
static lv_obj_t* s_teTa    = nullptr;
static lv_obj_t* s_teKb    = nullptr;
static void (*s_teOnSave)(const char*) = nullptr;
static TextEditFlow s_teFlow = {};
static uint32_t s_editSeq = 0;
static lv_obj_t* s_teHint  = nullptr;      // the rule, stated before typing
static lv_obj_t* s_teErr   = nullptr;      // a refusal, in the hint's place
static bool      s_teErrOn = false;        // change cache (rule 8)
static bool      s_teRefused = false;      // set by texteditRefuse() in onSave

// static-IP chained entry
static String s_ipVals[4];
static int    s_ipStep = -1;

// coords editor
static lv_obj_t *s_taLat, *s_taLon, *s_coordKb;

// ============================================================
//  Toast
// ============================================================
static void toast(const char* msg) {
  if (s_toast) { lv_obj_del(s_toast); s_toast = nullptr; }
  s_toast = lv_label_create(lv_layer_top());
  lv_label_set_text(s_toast, msg);
  lv_obj_set_style_text_font(s_toast, F_UI15, 0);
  lv_obj_set_style_text_color(s_toast, C_IVORY, 0);
  lv_obj_set_style_bg_color(s_toast, C_CARD_HI, 0);
  lv_obj_set_style_bg_opa(s_toast, 235, 0);
  lv_obj_set_style_radius(s_toast, R_MD, 0);
  lv_obj_set_style_pad_hor(s_toast, 16, 0);
  lv_obj_set_style_pad_ver(s_toast, 9, 0);
  lv_obj_set_style_border_color(s_toast, C_BORDER, 0);
  lv_obj_set_style_border_opa(s_toast, 60, 0);
  lv_obj_set_style_border_width(s_toast, 1, 0);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -18);
  s_toastHideAt = millis() + 1800;
}
void uiToast(const char* msg) { toast(msg); }

// ============================================================
//  Small builders
// ============================================================
static lv_obj_t* mkCloseBtn(lv_obj_t* parent, lv_event_cb_t cb) {
  lv_obj_t* b = lv_btn_create(parent);
  // 40 px is 7.6 mm and this is the ONLY exit from every overlay screen.
  // There is 24 px of PAGE_PAD and an empty title bar around it.
  lv_obj_set_size(b, CLOSE_BTN_S, CLOSE_BTN_S);
  lv_obj_set_style_radius(b, R_MD, 0);
  lv_obj_set_style_bg_color(b, C_CARD_HI, 0);
  lv_obj_set_style_bg_opa(b, 150, 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -CLOSE_BTN_DX, CLOSE_BTN_Y);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, LV_SYMBOL_CLOSE);
  lv_obj_set_style_text_font(l, F_SYM16, 0);
  lv_obj_set_style_text_color(l, C_IVORY2, 0);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
  return b;
}

static lv_obj_t* mkTitle(lv_obj_t* parent, const char* upperText) {
  lv_obj_t* t = lv_label_create(parent);
  lv_label_set_text(t, upperText);              // F_L28 is uppercase-only
  lv_obj_set_style_text_font(t, F_L28, 0);
  lv_obj_set_style_text_color(t, C_IVORY, 0);
  lv_obj_set_pos(t, PAGE_PAD, 24);      // was 28 -- three margins across three screens
  return t;
}

static lv_obj_t* mkGroup(lv_obj_t* col, const char* title) {
  lv_obj_t* g = lv_obj_create(col);
  lv_obj_remove_style_all(g);
  lv_obj_set_width(g, 364);
  lv_obj_set_height(g, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(g, C_SURF, 0);
  lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);   // same fill as the main cards
  lv_obj_set_style_radius(g, R_MD, 0);
  lv_obj_set_style_border_color(g, C_BORDER, 0);
  lv_obj_set_style_border_opa(g, 20, 0);
  lv_obj_set_style_border_width(g, 1, 0);
  lv_obj_set_style_pad_hor(g, 14, 0);
  lv_obj_set_style_pad_ver(g, 10, 0);
  lv_obj_set_flex_flow(g, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(g, 0, 0);
  lv_obj_clear_flag(g, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* t = lv_label_create(g);
  lv_label_set_text(t, title);
  lv_obj_add_style(t, &st_microlbl, 0);
  lv_obj_set_style_text_color(t, C_CY_SOFT, 0);
  lv_obj_set_style_pad_bottom(t, 4, 0);
  return g;
}

static const int SET_KEY_W = 148;   // leaves ~186 px for the value cluster

static lv_obj_t* mkRow(lv_obj_t* group, const char* key, bool divider) {
  if (divider) {
    lv_obj_t* h = lv_obj_create(group);
    lv_obj_remove_style_all(h);
    lv_obj_add_style(h, &st_hair, 0);
    lv_obj_set_size(h, LV_PCT(100), 1);
  }
  lv_obj_t* r = lv_obj_create(group);
  lv_obj_remove_style_all(r);
  // 44 px, not 33 (6.3 mm) -- the corner glyphs on the main screen were given
  // tiled 48 px plates and this screen never got the same treatment, even
  // though mis-tapping HELI instead of MIL silently changes what the radar
  // shows, with no undo.
  //
  // HEIGHT, not ext_click_area. Extending a 33 px row by 8 each side inside a
  // stack with no row gap makes every neighbour overlap by 15 px, and LVGL
  // hit-tests the topmost child first -- so the bottom of each row fired the
  // row BELOW it. In SYSTEM that put "Reboot device" under the lower edge of
  // "Panel password". An ext_click_area is only ever free when there is empty
  // space to grow into.
  lv_obj_set_size(r, LV_PCT(100), 44);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* k = lv_label_create(r);
  lv_label_set_text(k, key);
  lv_obj_set_style_text_font(k, F_UI15, 0);
  lv_obj_set_style_text_color(k, C_IVORY, 0);
  // Fixed width, ellipsised. The body face went 15 px -> 18 px, which widened
  // every key by ~20% and pushed the densest rows (Night mode, Aircraft class)
  // past the row width — LVGL flex does not shrink children, it overflows, so
  // the value cluster ended up drawn on top of the key.
  //
  // And one line HIGH. LONG_DOT only dots when the height is fixed; with
  // SIZE_CONTENT the label wraps instead, which is how "Web & API password"
  // came out on two lines with its value beside the first.
  lv_obj_set_size(k, SET_KEY_W, lv_font_get_line_height(F_UI15));
  lv_label_set_long_mode(k, LV_LABEL_LONG_DOT);
  return r;
}

// right-side "value ›" cluster; returns the value label.
// HARDWARE-VERIFIED FIX: SIZE_CONTENT flex boxes under-measured and clipped
// values from the LEFT ("DHCP" -> "CP"). Everything is fixed-width now: the
// label ellipsizes on the right (LONG_DOT needs a set width to engage) and
// short values right-align against the chevron.
static lv_obj_t* mkChevronValue(lv_obj_t* row, const char* val) {
  lv_obj_t* box = lv_obj_create(row);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, 222, 24);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(box, 7, 0);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* v = lv_label_create(box);
  lv_obj_set_width(v, 200);
  lv_label_set_text(v, val);
  lv_obj_set_style_text_font(v, F_MONO13, 0);
  lv_obj_set_style_text_color(v, C_IVORY2, 0);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
  lv_obj_t* c = lv_label_create(box);
  lv_label_set_text(c, "›");                 // ›
  lv_obj_set_style_text_font(c, F_MONO13, 0);
  lv_obj_set_style_text_color(c, C_CY, 0);
  return v;
}

static lv_obj_t* mkSwitch(lv_obj_t* row, bool on, lv_event_cb_t cb) {
  lv_obj_t* sw = lv_switch_create(row);
  lv_obj_set_size(sw, 40, 22);
  lv_obj_set_style_bg_color(sw, lv_color_hex(0x3a4a5a), 0);
  lv_obj_set_style_bg_color(sw, C_CY, LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(sw, C_INK, LV_PART_KNOB);
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
  return sw;
}

static bool swOn(lv_obj_t* sw) { return lv_obj_has_state(sw, LV_STATE_CHECKED); }

// ============================================================
//  Refresh helpers
// ============================================================
static void refreshLocationRows() {
  char b[36];
  snprintf(b, sizeof(b), "%.3f, %.3f", g_set.homeLat, g_set.homeLon);
  lv_label_set_text(s_vCoords, b);
  snprintf(b, sizeof(b), "%d %s", unitsDistI((float)g_set.rangeKm),
           unitsDistLabel());
  lv_label_set_text(s_vRange, b);
}
static void refreshNightRow() {
  char b[16];
  snprintf(b, sizeof(b), "%02d:%02d-%02d:%02d",
           g_set.nightFromMin / 60, g_set.nightFromMin % 60,
           g_set.nightToMin / 60, g_set.nightToMin % 60);
  lv_label_set_text(s_vNight, b);
}
static void refreshFilterRows() {
  if (g_set.filtAltLo == 0 && g_set.filtAltHi == 0)
    lv_label_set_text(s_vAlt, "any");
  else {
    char b[24];
    snprintf(b, sizeof(b), "%d-%d ft", g_set.filtAltLo, g_set.filtAltHi);
    lv_label_set_text(s_vAlt, b);
  }
  lv_label_set_text(s_vWatch,
                    g_set.watchlist.length() ? g_set.watchlist.c_str() : "none");
  static const uint8_t bits[4] = {FCLS_AIRLINER, FCLS_LIGHT, FCLS_HELI, FCLS_MIL};
  for (int i = 0; i < 4; i++) {
    bool on = g_set.filtCls & bits[i];
    // Outlined when active, ghosted when inactive. Solid cyan fills made the
    // FILTER ROW the highest-contrast thing on the settings screen -- above the
    // section headers -- and cyan was already doing four unrelated jobs here
    // (headers, toggles, chips, the repo link). Solid fill is now reserved for
    // toggles: one role, one treatment.
    lv_obj_set_style_bg_color(s_chip[i], C_CY, 0);
    lv_obj_set_style_bg_opa(s_chip[i], on ? 28 : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_chip[i], 1, 0);
    lv_obj_set_style_border_color(s_chip[i], on ? C_CY : C_BORDER, 0);
    lv_obj_set_style_border_opa(s_chip[i], on ? 140 : 50, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(s_chip[i], 0),
                                on ? C_CY : C_MUTE, 0);
  }
}
static void refreshFavBtns() {
  for (int i = 0; i < AR_MAX_FAVS; i++) {
    lv_obj_t* l = lv_obj_get_child(s_favBtn[i], 0);
    char b[3];
    if (g_set.favUsed[i]) { snprintf(b, sizeof(b), "%d", i + 1); }
    else                  { snprintf(b, sizeof(b), "+"); }
    lv_label_set_text(l, b);
    lv_obj_set_style_bg_opa(s_favBtn[i], g_set.favUsed[i] ? 40 : 0, 0);
    lv_obj_set_style_border_color(s_favBtn[i],
                                  g_set.favUsed[i] ? C_CY : C_FAINT, 0);
    lv_obj_set_style_text_color(l, g_set.favUsed[i] ? C_CY : C_DIM, 0);
  }
}
static void refreshNetworkRows() {
  lv_label_set_text(s_vWifi,
                    g_set.wifiSsid.length() ? g_set.wifiSsid.c_str() : "none");
  lv_label_set_text(s_vIpMode, g_set.netStatic ? "STATIC" : "DHCP");
  // show host part of feeder url, never its user:pass (R2-S5)
  char red[AR_URL_MAX + 1];
  httpUrlRedact(g_set.feedUrl.c_str(), red, sizeof(red));
  String u = red;
  int p = u.indexOf("://");
  if (p >= 0) u = u.substring(p + 3);
  p = u.indexOf('/');
  if (p >= 0) u = u.substring(0, p);
  lv_label_set_text(s_vFeed, u.c_str());
  lv_label_set_text(s_vPPass, g_set.panelPass.length() ? "set" : "off");
}

void settingsRefresh() {
  refreshLocationRows();
  refreshNightRow();
  refreshFilterRows();
  refreshFavBtns();
  refreshNetworkRows();
  lv_obj_add_state(s_swLabels, LV_STATE_CHECKED);
  if (!g_set.showLabels) lv_obj_clear_state(s_swLabels, LV_STATE_CHECKED);
  if (g_set.nightEn) lv_obj_add_state(s_swNight, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swNight, LV_STATE_CHECKED);
  if (g_set.wxEn) lv_obj_add_state(s_swWx, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swWx, LV_STATE_CHECKED);
  lv_label_set_text(s_vUnits, unitsName());
  lv_label_set_text(s_vTz, tzNameOf(g_set.tz.c_str()));
  if (g_set.clock24) lv_obj_add_state(s_sw24h, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_sw24h, LV_STATE_CHECKED);
  if (g_set.issEn) lv_obj_add_state(s_swIss, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swIss, LV_STATE_CHECKED);
  if (g_set.logoEn) lv_obj_add_state(s_swLogo, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swLogo, LV_STATE_CHECKED);
  if (g_set.mapEn) lv_obj_add_state(s_swMap, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swMap, LV_STATE_CHECKED);
  if (g_set.mqttEn) lv_obj_add_state(s_swMqtt, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swMqtt, LV_STATE_CHECKED);
  if (s_footIp) {
    if (g_wifiUp) {
      char b[40];
      snprintf(b, sizeof(b), "http://%s", WiFi.localIP().toString().c_str());
      lv_label_set_text(s_footIp, b);
    } else lv_label_set_text(s_footIp, "offline");
  }
}

// ============================================================
//  Location actions
// ============================================================
static void applyNewLocation() {
  settingsSaveLocation();
  for (int i = 0; i < AR_MAX_TRACKS; i++) g_tracks[i].valid = false;
  g_selHex[0] = 0;
  g_orderN = 0;          // stale order would report the OLD location's nearest
  feederKick();
  mapRequestRefresh();
  enrichKickWeather();
}

static void favClicked(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED ||
      (lv_event_get_code(e) == LV_EVENT_CLICKED && !g_set.favUsed[i])) {
    g_set.favLat[i] = g_set.homeLat;
    g_set.favLon[i] = g_set.homeLon;
    g_set.favName[i] = "SET";
    g_set.favUsed[i] = true;
    settingsSaveFavs();
    refreshFavBtns();
    toast("Location saved to slot");
    return;
  }
  if (lv_event_get_code(e) == LV_EVENT_CLICKED && g_set.favUsed[i]) {
    g_set.homeLat = g_set.favLat[i];
    g_set.homeLon = g_set.favLon[i];
    applyNewLocation();
    refreshLocationRows();
    toast("Location loaded");
  }
}

// ============================================================
//  Text-edit save callbacks (plain functions, chained where needed)
// ============================================================
static void saveNight(const char* v) {
  int fh, fm, th, tm;
  if (sscanf(v, "%d:%d-%d:%d", &fh, &fm, &th, &tm) == 4 &&
      fh >= 0 && fh < 24 && th >= 0 && th < 24 &&
      fm >= 0 && fm < 60 && tm >= 0 && tm < 60) {
    g_set.nightFromMin = fh * 60 + fm;
    g_set.nightToMin = th * 60 + tm;
    settingsSaveDisplay();
    refreshNightRow();
    toast("Night hours saved");
  } else toast("Use HH:MM-HH:MM");
}
static void saveAltFilter(const char* v) {
  int lo, hi;
  if (sscanf(v, "%d-%d", &lo, &hi) == 2 && lo >= 0 && hi >= 0 &&
      lo <= 60000 && hi <= 60000 && (hi == 0 || lo < hi)) {
    g_set.filtAltLo = lo; g_set.filtAltHi = hi;
    settingsSaveFilters();
    refreshFilterRows();
    tracksRebuildOrder();
    toast("Altitude filter saved");
  } else toast("Use LO-HI ft (0-0 = off)");
}
static void saveWatchlist(const char* v) {
  String s(v);
  s.trim();
  if (s.length() > AR_WATCHLIST_LEN) { toast("Too long"); return; }
  g_set.watchlist = s;
  settingsSaveFilters();
  refreshFilterRows();
  toast("Watchlist saved");
}
bool settingsApplyFeeder(const char* v) {
  // Trim, "http://" for a bare host, then the same checks as the console
  // (review R2-S11): an over-long URL used to be stored and silently cut.
  // The editor shows the URL without its user:pass (review S-L4), so that
  // form coming back unchanged keeps the stored credentials (rule 14).
  char url[AR_URL_MAX + 1];
  const FeedUrlAction a = feedUrlDecidePanel(g_set.feedUrl.c_str(), v, url, sizeof(url));
  if (a == FEED_URL_INVALID) {
    String t(v);
    t.trim();
    texteditRefuse(t.length() ? "Not saved: not a feeder URL" : "Not saved: the URL is empty");
    return false;
  }
  if (a == FEED_URL_KEEP) {
    toast("Feeder unchanged");
    return true;
  }
  const String s(url);
  g_set.feedUrl = s;
  g_prefs.putString("feed", s);
  feederUpdateSrcName();
  feederKick();
  refreshNetworkRows();
  toast("Feeder saved");
  return true;
}
static void saveFeeder(const char* v) { settingsApplyFeeder(v); }
// What the feeder editors show: the URL without its user:pass (review S-L4),
// and, when there was one, a hint that it is hidden -- the console's R3-S5.
void settingsFeederShown(char* out, size_t cap) {
  httpUrlRedact(g_set.feedUrl.c_str(), out, cap);
}
const char* settingsFeederHint() {
  return httpUrlHasUserinfo(g_set.feedUrl.c_str())
             ? "Its user:pass is hidden. To change the URL, type them again."
             : nullptr;
}
static void saveMqttUri(const char* v) {
  const MqttUriAction a = mqttUriDecidePanel(v);   // review R2-S11
  if (a == MQTT_URI_INVALID) { texteditRefuse("Not saved: use mqtt://host[:port]"); return; }
  String s(v);
  s.trim();
  g_set.mqttUri = (a == MQTT_URI_CLEAR) ? String() : s;
  settingsSaveNetworkExtras();
  mqttRestart();
  toast("MQTT saved");
}
bool settingsApplyPanelPass(const char* v) {
  // S12: any non-empty string used to become the password guarding /update.
  // Empty still turns it off; anything else must be 8-64 printable ASCII.
  if (panelPassDecidePanel(v) == PPASS_INVALID) {
    texteditRefuse("Not saved: use " AR_STR(AR_PPASS_MIN) "-" AR_STR(AR_PPASS_MAX) " characters");
    return false;
  }
  g_set.panelPass = String(v);
  settingsSaveNetworkExtras();
  refreshNetworkRows();
  toast(g_set.panelPass.length() ? "Password set" : "Password off");
  return true;
}
static void savePanelPass(const char* v) { settingsApplyPanelPass(v); }

// --- static IP chain: IP -> GW -> MASK -> DNS -> confirm reboot ---
static void ipChainNext(const char* v);
static void ipChainOpen() {
  static const char* titles[4] = {"IP ADDRESS", "GATEWAY", "SUBNET MASK",
                                  "DNS (BLANK = GATEWAY)"};
  static const char* defs[4] = {"", "", "255.255.255.0", ""};
  texteditOpen(titles[s_ipStep],
               s_ipVals[s_ipStep].length() ? s_ipVals[s_ipStep].c_str()
                                           : defs[s_ipStep],
               false, ipChainNext);
}
static void rebootMsgboxCb(lv_event_t* e) {
  lv_obj_t* mb = lv_event_get_current_target(e);
  const char* txt = lv_msgbox_get_active_btn_text(mb);
  if (txt && !strcmp(txt, "Reboot")) { delay(150); ESP.restart(); }
  lv_msgbox_close(mb);
}
static void confirmReboot(const char* body) {
  static const char* btns[] = {"Reboot", "Cancel", ""};
  lv_obj_t* mb = lv_msgbox_create(NULL, "Apply settings", body, btns, false);
  lv_obj_center(mb);
  lv_obj_add_event_cb(mb, rebootMsgboxCb, LV_EVENT_VALUE_CHANGED, NULL);
}
static void ipChainNext(const char* v) {
  String s(v);
  s.trim();
  IPAddress tmp;
  bool blankDnsOk = (s_ipStep == 3 && s.length() == 0);
  if (!blankDnsOk && !tmp.fromString(s)) { toast("Invalid address"); ipChainOpen(); return; }
  s_ipVals[s_ipStep] = s;
  if (++s_ipStep < 4) { ipChainOpen(); return; }
  // done — persist + reboot confirm
  g_set.netStatic = true;
  g_set.netIp = s_ipVals[0]; g_set.netGw = s_ipVals[1];
  g_set.netMask = s_ipVals[2]; g_set.netDns = s_ipVals[3];
  g_prefs.putBool("nstat", true);
  g_prefs.putString("nip", g_set.netIp);
  g_prefs.putString("ngw", g_set.netGw);
  g_prefs.putString("nmask", g_set.netMask);
  g_prefs.putString("ndns", g_set.netDns);
  s_ipStep = -1;
  refreshNetworkRows();
  confirmReboot("Static IP saved. Reboot to apply?");
}

// ============================================================
//  Row / switch event handlers
// ============================================================
static void openCoords(lv_event_t*)   { uiShow(SCR_COORDS); }
static void cycleRangeRow(lv_event_t*){ uiCycleRange(+1); refreshLocationRows(); }
static void editNight(lv_event_t*) {
  char b[16];
  snprintf(b, sizeof(b), "%02d:%02d-%02d:%02d",
           g_set.nightFromMin / 60, g_set.nightFromMin % 60,
           g_set.nightToMin / 60, g_set.nightToMin % 60);
  texteditOpen("NIGHT HOURS", b, false, saveNight);
}
static void editAlt(lv_event_t*) {
  char b[24];
  snprintf(b, sizeof(b), "%d-%d", g_set.filtAltLo, g_set.filtAltHi);
  texteditOpen("ALTITUDE LO-HI FT", b, false, saveAltFilter);
}
static void editWatch(lv_event_t*) {
  texteditOpen("WATCHLIST (CSV PREFIXES)", g_set.watchlist.c_str(), false,
               saveWatchlist);
}
static void editFeeder(lv_event_t*) {
  char red[AR_URL_MAX + 1];
  settingsFeederShown(red, sizeof(red));
  TextEditFlow flow = {};
  const char* credHint = settingsFeederHint();
  flow.hint = credHint ? credHint : SET_HINT_FEED;
  texteditOpenFlow("FEEDER URL", red, false, saveFeeder, flow);
}
// The rule before typing: the owner set a 4-character password that was
// refused, and nothing on this screen had said there was a minimum.
static void editPPass(lv_event_t*) {
  TextEditFlow flow = {};
  flow.hint = SET_HINT_PPASS;
  texteditOpenFlow("WEB & API PASSWORD", "", true, savePanelPass, flow);
}
static void mqttRowLong(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_LONG_PRESSED) return;
  TextEditFlow flow = {};
  flow.hint = SET_HINT_MQTT;
  texteditOpenFlow("MQTT URI", g_set.mqttUri.c_str(), false, saveMqttUri, flow);
}
static void toggleIpMode(lv_event_t*) {
  if (g_set.netStatic) {
    g_set.netStatic = false;
    g_prefs.putBool("nstat", false);
    refreshNetworkRows();
    confirmReboot("Switch to DHCP. Reboot to apply?");
  } else {
    s_ipStep = 0;
    s_ipVals[0] = g_set.netIp; s_ipVals[1] = g_set.netGw;
    s_ipVals[2] = g_set.netMask; s_ipVals[3] = g_set.netDns;
    ipChainOpen();
  }
}
static void rebootRow(lv_event_t*) { confirmReboot("Reboot the device now?"); }

static void swLabelsCb(lv_event_t*) { g_set.showLabels = swOn(s_swLabels); settingsSaveDisplay(); scopeUpdate(millis()); }
static void swNightCb(lv_event_t*)  { g_set.nightEn = swOn(s_swNight); settingsSaveDisplay(); if (!g_set.nightEn) halBacklight(true); }
static void swWxCb(lv_event_t*)     { g_set.wxEn = swOn(s_swWx); settingsSaveDisplay(); }
// Two systems, so a tap toggles rather than opening a list for two entries.
// If a third (nautical) is ever added this becomes a picker like the timezone.
static void unitsRow(lv_event_t*) {
  g_set.units = unitsImperial() ? AR_UNITS_METRIC : AR_UNITS_IMPERIAL;
  settingsSaveDisplay();
  lv_label_set_text(s_vUnits, unitsName());
  refreshLocationRows();          // the Range row is in kilometres or miles
  cardsUpdate(millis());          // and so is every reading on the main screen
  scopeUpdate(millis());
  scopeRelabelRings();
}

static void tzPicked(int idx) {
  if (idx < 0 || idx >= kTimezoneCount) return;
  g_set.tz = kTimezones[idx].posix;
  settingsSaveNetworkExtras();
  configTzTime(g_set.tz.c_str(), "pool.ntp.org", "time.nist.gov");
  lv_label_set_text(s_vTz, tzNameOf(g_set.tz.c_str()));
  toast("Time zone set");
}
static void editTz(lv_event_t*) {
  static const char* names[kTimezoneCount];
  for (int i = 0; i < kTimezoneCount; i++) names[i] = kTimezones[i].name;
  pickerOpen("TIME ZONE", names, kTimezoneCount,
             tzIndexOf(g_set.tz.c_str()), tzPicked);
}
static void sw24hCb(lv_event_t*)    { g_set.clock24 = swOn(s_sw24h); settingsSaveDisplay(); }
static void swIssCb(lv_event_t*)    { g_set.issEn = swOn(s_swIss); settingsSaveDisplay(); }
static void swLogoCb(lv_event_t*)   { g_set.logoEn = swOn(s_swLogo); settingsSaveDisplay(); }
static void swMapCb(lv_event_t*)    { g_set.mapEn = swOn(s_swMap); settingsSaveDisplay(); if (g_set.mapEn) mapRequestRefresh(); scopeApplyMapImage(); }
static void swMqttCb(lv_event_t*)   { g_set.mqttEn = swOn(s_swMqtt); settingsSaveNetworkExtras(); mqttRestart(); }

static void chipCb(lv_event_t* e) {
  static const uint8_t bits[4] = {FCLS_AIRLINER, FCLS_LIGHT, FCLS_HELI, FCLS_MIL};
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  g_set.filtCls ^= bits[i];
  g_set.filtCls |= FCLS_OTHER;                  // OTHER never filtered off
  settingsSaveFilters();
  refreshFilterRows();
  tracksRebuildOrder();
}

// ============================================================
//  Wi-Fi flow
// ============================================================
static String s_scanSsid[AR_MAX_SCAN_APS];    // full SSIDs (labels are lossy)

// The core's own values, which logic/wifi_flow restates without the include.
static_assert(WF_SCAN_RUNNING == WIFI_SCAN_RUNNING, "scanComplete() changed");
static_assert(WF_SCAN_FAILED == WIFI_SCAN_FAILED, "scanComplete() changed");

static bool staUp() { return WiFi.status() == WL_CONNECTED; }
static void wifiBuildList(int n);
static void wifiCommit();

static void wifiShowMsg(const char* text) {
  if (!s_wifiMsg) return;
  lv_label_set_text(s_wifiMsg, text);
  lv_obj_clear_flag(s_wifiMsg, LV_OBJ_FLAG_HIDDEN);
}

// Executes what logic/wifi_flow decided, in its bit order. That order is the
// v7.2.6 fix: a station still retrying a wrong password refuses every scan
// (esp_wifi_scan_start: ESP_ERR_WIFI_STATE), so the attempt is stopped
// first. Auto-reconnect goes off with it -- a failure already queued would
// otherwise re-arm the connect -- and back on with the next BEGIN or RESUME,
// which rule 2's re-association after a dropout depends on. Nothing here
// erases a credential: disconnect(false, false) keeps the radio on and the
// core's config, and the app's own "ssid"/"pass" keys are not touched.
static void wifiRun(uint16_t a, int scanN) {
  if (a & WFA_STOP_STA) {
    WiFi.setAutoReconnect(false);
    // Not before the radio exists: the first boot's scan runs before any
    // WiFi.mode(), and esp_wifi_disconnect() would only log an error.
    if (WiFi.getMode() != WIFI_OFF) WiFi.disconnect(false, false);
  }
  if (a & WFA_CONN_FAIL) toast("Connection failed");
  if (a & WFA_SCAN_UI) {
    wifiShowMsg("Scanning...");
    if (s_wifiList) lv_obj_clean(s_wifiList);
  }
  if (a & WFA_SCAN) {
    WiFi.scanDelete();
    WiFi.scanNetworks(true /*async*/);   // a refusal shows up in scanComplete()
  }
  if (a & WFA_LIST) wifiBuildList(scanN);
  if (a & WFA_SCAN_FAIL) wifiShowMsg("Scan failed - RESCAN to retry");
  if (a & WFA_BEGIN) {
    char b[64];
    snprintf(b, sizeof(b), "Connecting to %s ...", s_pendSsid.c_str());
    wifiShowMsg(b);
    if (s_wifiList) lv_obj_clean(s_wifiList);
    WiFi.setAutoReconnect(true);
    WiFi.disconnect();
    WiFi.mode(WIFI_STA);
    WiFi.begin(s_pendSsid.c_str(), s_pendPass.c_str());
  }
  if (a & WFA_COMMIT) wifiCommit();
  if (a & WFA_RESUME) {
    WiFi.setAutoReconnect(true);
    WiFi.begin(g_set.wifiSsid.c_str(), g_set.wifiPass.c_str());
  }
}

static void wifiStartScan() { wifiRun(wifiFlowScan(&s_wf, millis(), staUp()), 0); }
void wifiScreenOpen() { wifiStartScan(); uiShow(SCR_WIFI); }
static void openWifi(lv_event_t*) { wifiScreenOpen(); }
// Leaving without connecting anywhere: a station stopped for the scan would
// otherwise stay stopped until a reboot, and a connect still in flight is
// abandoned for the stored network (logic/wifi_flow, review S-M1).
static void wifiLeave() {
  wifiRun(wifiFlowLeave(&s_wf, staUp(), g_set.wifiSsid.length() > 0), 0);
}

static void wifiPassSaved(const char* pass) {
  // The console's limit (web.cpp handleWifi); longer was handed to the radio
  if (!wifiPassValid(pass)) {
    texteditRefuse("Not saved: up to " AR_STR(AR_WIFI_PASS_MAX) " characters");
    return;
  }
  s_pendPass = pass;
  uiShow(SCR_WIFI);
  wifiRun(wifiFlowConnect(&s_wf, millis()), 0);
}
// The password editor's close (its button or the keyboard's close key). In
// settings it is a way off the Wi-Fi screen. In the first run it is one step
// back, to the list: v7.2.6 sent both to settings, so the keyboard's
// lower-left key skipped Wi-Fi setup altogether.
static void wifiPassCancel() {
  if (uiFirstRunActive()) { uiShow(SCR_WIFI); return; }
  wifiLeave();
  uiShow(SCR_SETTINGS);
}
static void wifiPassOpen() {
  TextEditFlow flow = {};
  flow.onCancel = wifiPassCancel;
  flow.hint = SET_HINT_WIFIPASS;
  texteditOpenFlow("PASSWORD", "", true, wifiPassSaved, flow);
}
static void wifiNetClicked(lv_event_t* e) {
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  if (idx < 0 || idx >= AR_MAX_SCAN_APS || !s_scanSsid[idx].length()) return;
  s_pendSsid = s_scanSsid[idx];        // full SSID, never parsed off the label
  wifiPassOpen();
}
// OTHER: a network that does not broadcast its name, or one the scan missed
// (review S-L5). With no close on the first run's Wi-Fi step, a site whose
// only network is hidden had no way forward. The name is taken whole -- an
// SSID may hold spaces -- and checked as the console checks it.
static void wifiOtherSaved(const char* v);
static void wifiOtherOpen() {
  TextEditFlow flow = {};
  flow.onCancel = wifiPassCancel;            // the same way back as the password
  flow.hint = "For a network that does not broadcast its name. Case matters.";
  texteditOpenFlow("NETWORK NAME (SSID)", "", false, wifiOtherSaved, flow);
}
static void wifiOtherSaved(const char* v) {
  if (!wifiSsidValid(v)) {
    texteditRefuse("Not saved: 1 to " AR_STR(AR_SSID_MAX) " characters");
    return;
  }
  s_pendSsid = v;
  wifiPassOpen();
}
static void wifiOtherBtn(lv_event_t*) { wifiOtherOpen(); }
static void wifiRescan(lv_event_t*) { wifiStartScan(); }
static void wifiBack(lv_event_t*) {
  if (uiFirstRunActive()) return;          // hidden then: nothing is before Wi-Fi
  wifiLeave();
  uiShow(SCR_SETTINGS);
}
// First run, with a network already stored (back from the location step, or
// a stored network that was down at boot): carry on with the stored one.
// Pressed while "Connecting..." is up, it abandons that attempt like close
// does -- NEXT means "keep what is stored", and the step it leads to is not
// held up by a connect that may take 15 s to fail.
static void wifiNext(lv_event_t*) {
  wifiLeave();
  uiFirstRunEvent(FR_WIFI, FRE_COMPLETED);
}

void wifiScreenFirstRun(bool inFirstRun, bool canContinue) {
  const bool hideClose = inFirstRun, showNext = inFirstRun && canContinue;
  if (s_wifiClose && hideClose != s_wifiFrClose) {      // rule 8
    if (hideClose) lv_obj_add_flag(s_wifiClose, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s_wifiClose, LV_OBJ_FLAG_HIDDEN);
    s_wifiFrClose = hideClose;
  }
  if (s_wifiNext && showNext != s_wifiFrNext) {
    if (showNext) lv_obj_clear_flag(s_wifiNext, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_wifiNext, LV_OBJ_FLAG_HIDDEN);
    s_wifiFrNext = showNext;
  }
}

static void wifiBuildList(int n) {
  if (!s_wifiList) return;
  lv_obj_clean(s_wifiList);
  if (s_wifiMsg) lv_obj_add_flag(s_wifiMsg, LV_OBJ_FLAG_HIDDEN);
  int shown = 0;
  for (int i = 0; i < n && shown < AR_MAX_SCAN_APS; i++) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    bool dup = false;                           // dedup by ssid
    for (int j = 0; j < i; j++) if (WiFi.SSID(j) == ssid) { dup = true; break; }
    if (dup) continue;
    s_scanSsid[shown] = ssid;                   // keep the FULL ssid for connect
    lv_obj_t* b = lv_btn_create(s_wifiList);
    lv_obj_set_size(b, LV_PCT(100), 46);
    lv_obj_set_style_bg_color(b, C_CARD_HI, 0);
    lv_obj_set_style_bg_opa(b, 140, 0);
    lv_obj_set_style_radius(b, R_MD, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t* l = lv_label_create(b);
    char t[48];
    snprintf(t, sizeof(t), "%s  (%d)", ssid.substring(0, 24).c_str(), WiFi.RSSI(i));
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, F_UI15, 0);
    lv_obj_set_style_text_color(l, C_IVORY, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_add_event_cb(b, wifiNetClicked, LV_EVENT_CLICKED,
                        (void*)(intptr_t)shown);
    shown++;
  }
  for (int i = shown; i < AR_MAX_SCAN_APS; i++) s_scanSsid[i] = "";
  WiFi.scanDelete();
  // An empty list said nothing at all (review I13).
  if (!shown) wifiShowMsg("No networks found. RESCAN, or OTHER for a hidden one.");
}

void wifiScreenBuild() {
  lv_obj_t* root = uiScreenRoot(SCR_WIFI);
  mkTitle(root, "WI-FI");
  s_wifiClose = mkCloseBtn(root, wifiBack);
  s_wifiMsg = lv_label_create(root);
  lv_label_set_text(s_wifiMsg, "Scanning...");
  lv_obj_set_style_text_font(s_wifiMsg, F_UI15, 0);
  lv_obj_set_style_text_color(s_wifiMsg, C_IVORY2, 0);
  lv_obj_align(s_wifiMsg, LV_ALIGN_TOP_LEFT, 30, 84);

  s_wifiList = lv_obj_create(root);
  lv_obj_remove_style_all(s_wifiList);
  lv_obj_set_pos(s_wifiList, 28, 112);
  lv_obj_set_size(s_wifiList, 500, 350);
  lv_obj_set_flex_flow(s_wifiList, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_wifiList, 8, 0);

  lv_obj_t* rescan = lv_btn_create(root);
  lv_obj_set_size(rescan, WIFI_BTN_W, WIFI_BTN_H);
  lv_obj_set_pos(rescan, WIFI_BTN_X, WIFI_BTN_Y);
  lv_obj_set_style_bg_color(rescan, C_CY, 0);
  lv_obj_set_style_radius(rescan, R_MD, 0);
  lv_obj_t* rl = lv_label_create(rescan);
  lv_label_set_text(rl, "RESCAN");
  lv_obj_set_style_text_font(rl, F_UI15, 0);
  lv_obj_set_style_text_color(rl, C_INK, 0);
  lv_obj_center(rl);
  lv_obj_add_event_cb(rescan, wifiRescan, LV_EVENT_CLICKED, NULL);

  // Outlined, under RESCAN: picking a network is still the main action here.
  lv_obj_t* other = lv_btn_create(root);
  lv_obj_set_size(other, WIFI_BTN_W, WIFI_BTN_H);
  lv_obj_set_pos(other, WIFI_BTN_X, WIFI_BTN_Y + WIFI_BTN_PITCH);
  lv_obj_set_style_bg_opa(other, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(other, C_CY, 0);
  lv_obj_set_style_border_opa(other, 140, 0);
  lv_obj_set_style_border_width(other, 1, 0);
  lv_obj_set_style_shadow_width(other, 0, 0);
  lv_obj_set_style_radius(other, R_MD, 0);
  lv_obj_t* ol = lv_label_create(other);
  lv_label_set_text(ol, "OTHER");
  lv_obj_set_style_text_font(ol, F_UI15, 0);
  lv_obj_set_style_text_color(ol, C_CY, 0);
  lv_obj_center(ol);
  lv_obj_add_event_cb(other, wifiOtherBtn, LV_EVENT_CLICKED, NULL);

  s_wifiNext = lv_btn_create(root);
  lv_obj_set_size(s_wifiNext, WIFI_BTN_W, WIFI_BTN_H);
  lv_obj_set_pos(s_wifiNext, WIFI_BTN_X, WIFI_BTN_Y + 2 * WIFI_BTN_PITCH);
  lv_obj_set_style_bg_opa(s_wifiNext, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(s_wifiNext, C_CY, 0);
  lv_obj_set_style_border_opa(s_wifiNext, 140, 0);
  lv_obj_set_style_border_width(s_wifiNext, 1, 0);
  lv_obj_set_style_shadow_width(s_wifiNext, 0, 0);
  lv_obj_set_style_radius(s_wifiNext, R_MD, 0);
  lv_obj_t* nl = lv_label_create(s_wifiNext);
  lv_label_set_text(nl, "NEXT");
  lv_obj_set_style_text_font(nl, F_UI15, 0);
  lv_obj_set_style_text_color(nl, C_CY, 0);
  lv_obj_center(nl);
  lv_obj_add_event_cb(s_wifiNext, wifiNext, LV_EVENT_CLICKED, NULL);
  lv_obj_add_flag(s_wifiNext, LV_OBJ_FLAG_HIDDEN);
}

// ============================================================
//  Generic picker (SCR_PICKER)
// ============================================================
// One screen, any list. Built once at boot with an empty body and refilled on
// open, because the alternative -- building a screen per list -- is what makes
// a settings UI sprawl. The rows are recreated per open rather than pooled:
// this runs on a user tap, not on a tick, so it is allowed to be simple.
static lv_obj_t* s_pickList = nullptr;
static lv_obj_t* s_pickTitle = nullptr;
static void (*s_pickCb)(int) = nullptr;

static void pickerBack(lv_event_t*) { uiShow(SCR_SETTINGS); }

static void pickerRowCb(lv_event_t* e) {
  const int idx = (int)(intptr_t)lv_event_get_user_data(e);
  void (*cb)(int) = s_pickCb;
  uiShow(SCR_SETTINGS);            // leave first: the callback may toast
  if (cb) cb(idx);
}

void pickerBuild() {
  lv_obj_t* root = uiScreenRoot(SCR_PICKER);
  s_pickTitle = mkTitle(root, "");
  mkCloseBtn(root, pickerBack);
  s_pickList = lv_obj_create(root);
  lv_obj_remove_style_all(s_pickList);
  lv_obj_set_pos(s_pickList, PAGE_PAD, 74);
  lv_obj_set_size(s_pickList, SCR_W - 2 * PAGE_PAD, SCR_H - 74 - PAGE_PAD);
  lv_obj_set_flex_flow(s_pickList, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_pickList, 6, 0);
  lv_obj_set_scroll_dir(s_pickList, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(s_pickList, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_style_bg_color(s_pickList, C_BORDER, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(s_pickList, 70, LV_PART_SCROLLBAR);
  lv_obj_set_style_width(s_pickList, 3, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(s_pickList, 2, LV_PART_SCROLLBAR);
}

void pickerOpen(const char* title, const char** names, int count, int sel,
                void (*onPick)(int)) {
  if (!s_pickList) return;
  s_pickCb = onPick;
  lv_label_set_text(s_pickTitle, title);
  lv_obj_clean(s_pickList);
  for (int i = 0; i < count; i++) {
    lv_obj_t* row = lv_obj_create(s_pickList);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), 44);        // same target as a settings row
    lv_obj_set_style_bg_color(row, i == sel ? C_CY : C_SURF, 0);
    lv_obj_set_style_bg_opa(row, i == sel ? 28 : LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, R_MD, 0);
    lv_obj_set_style_border_color(row, i == sel ? C_CY : C_BORDER, 0);
    lv_obj_set_style_border_opa(row, i == sel ? 140 : 20, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_pad_hor(row, 16, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, pickerRowCb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    lv_obj_t* l = lv_label_create(row);
    lv_label_set_text(l, names[i]);
    lv_obj_set_style_text_font(l, F_UI15, 0);
    lv_obj_set_style_text_color(l, i == sel ? C_CY : C_IVORY, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  }
  uiShow(SCR_PICKER);
  // Scroll the current choice into view -- a 27-entry list that always opens
  // at the top makes the user hunt for what is already set.
  if (sel >= 0) {
    lv_obj_t* row = lv_obj_get_child(s_pickList, sel);
    if (row) lv_obj_scroll_to_view(row, LV_ANIM_OFF);
  }
}

// ============================================================
//  Coordinates editor
// ============================================================
static void coordFocusCb(lv_event_t* e) {
  lv_keyboard_set_textarea(s_coordKb, lv_event_get_target(e));
}
static void coordSave(lv_event_t*) {
  // Rule 30, on the panel. The fields accept 0-9 . - in any order, and atof()
  // read the leading number and dropped the rest, so "12.5.3" was saved as
  // 12.5 and a lone "-" as 0. The web forms' whole-string parsers serve here.
  double la = 0, lo = 0;
  if (!parseLat(lv_textarea_get_text(s_taLat), &la) ||
      !parseLon(lv_textarea_get_text(s_taLon), &lo)) {
    toast("Invalid coordinates");
    return;
  }
  // 0,0 is what an erased device has, and storing it would only send the
  // next boot back to the first run's location step (logic/first_run).
  if (!firstRunLocationSet(la, lo)) {
    toast("0, 0 is not a location");
    return;
  }
  g_set.homeLat = la;
  g_set.homeLon = lo;
  applyNewLocation();
  refreshLocationRows();
  toast("Location saved");
  if (uiFirstRunActive()) uiFirstRunEvent(FR_LOCATION, FRE_COMPLETED);
  else uiShow(SCR_SETTINGS);
}
static void coordCancel(lv_event_t*) {
  if (uiFirstRunActive()) uiFirstRunEvent(FR_LOCATION, FRE_BACK);   // back to Wi-Fi
  else uiShow(SCR_SETTINGS);
}

void coordsScreenBuild() {
  lv_obj_t* root = uiScreenRoot(SCR_COORDS);
  mkTitle(root, "COORDINATES");
  mkCloseBtn(root, coordCancel);

  auto mkTa = [](lv_obj_t* root, int x, const char* ph) {
    lv_obj_t* ta = lv_textarea_create(root);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, ph);
    lv_textarea_set_max_length(ta, 12);
    lv_textarea_set_accepted_chars(ta, "0123456789.-");
    lv_obj_set_size(ta, 250, 52);
    lv_obj_set_pos(ta, x, 96);
    lv_obj_set_style_bg_color(ta, C_CARD_HI, 0);
    lv_obj_set_style_bg_opa(ta, 150, 0);
    lv_obj_set_style_text_font(ta, F_MONO13, 0);
    lv_obj_set_style_text_color(ta, C_IVORY, 0);
    lv_obj_set_style_radius(ta, R_MD, 0);
    lv_obj_add_event_cb(ta, coordFocusCb, LV_EVENT_FOCUSED, NULL);
    return ta;
  };
  s_taLat = mkTa(root, 28, "Latitude");
  s_taLon = mkTa(root, 296, "Longitude");

  lv_obj_t* save = lv_btn_create(root);
  lv_obj_set_size(save, 130, 52);
  lv_obj_set_pos(save, 570, 96);
  lv_obj_set_style_bg_color(save, C_CY, 0);
  lv_obj_set_style_radius(save, R_MD, 0);
  lv_obj_t* sl = lv_label_create(save);
  lv_label_set_text(sl, "SAVE");
  lv_obj_set_style_text_font(sl, F_UI15, 0);
  lv_obj_set_style_text_color(sl, C_INK, 0);
  lv_obj_center(sl);
  lv_obj_add_event_cb(save, coordSave, LV_EVENT_CLICKED, NULL);

  // Between the fields and the keypad, which is otherwise empty.
  lv_obj_t* hint = lv_label_create(root);
  lv_label_set_text(hint, "Decimal degrees. South and west are negative.");
  lv_obj_set_style_text_font(hint, F_UI15, 0);
  lv_obj_set_style_text_color(hint, C_IVORY2, 0);
  lv_obj_set_pos(hint, COORD_HINT_X, COORD_HINT_Y);

  s_coordKb = lv_keyboard_create(root);
  lv_keyboard_set_mode(s_coordKb, LV_KEYBOARD_MODE_NUMBER);
  lv_obj_set_size(s_coordKb, SCR_W, 240);
  lv_obj_align(s_coordKb, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_keyboard_set_textarea(s_coordKb, s_taLat);
  // The keypad's own OK and close keys do what SAVE and the close button do.
  // Unwired, they did nothing, and a close key that does nothing is how the
  // text keyboard's became a way out of Wi-Fi setup.
  lv_obj_add_event_cb(s_coordKb, coordSave, LV_EVENT_READY, NULL);
  lv_obj_add_event_cb(s_coordKb, coordCancel, LV_EVENT_CANCEL, NULL);
}

// SCR_COORDS entry values refresh
static void coordsPrefill() {
  if (!uiLocationSet()) {                 // the placeholders say what goes where
    lv_textarea_set_text(s_taLat, "");
    lv_textarea_set_text(s_taLon, "");
    return;
  }
  char b[16];
  snprintf(b, sizeof(b), "%.6f", g_set.homeLat);
  lv_textarea_set_text(s_taLat, b);
  snprintf(b, sizeof(b), "%.6f", g_set.homeLon);
  lv_textarea_set_text(s_taLon, b);
}

// ============================================================
//  Generic text editor
// ============================================================
// The close button and the keyboard's own close key (bottom left, which LVGL
// sends as LV_EVENT_CANCEL) are the same action, and where it goes belongs to
// whoever opened the editor. Most editors belong to settings.
static void teCancel() {
  s_ipStep = -1;                               // abort any chained flow
  void (*cb)() = s_teFlow.onCancel;
  if (cb) cb();
  else uiShow(SCR_SETTINGS);
}

// Hint or refusal in the strip under the field. Change-cached (rule 8): the
// textarea sends VALUE_CHANGED on every keystroke, and only the first one
// after a refusal has anything to change.
static void teShowErr(bool on) {
  if (on == s_teErrOn || !s_teErr) return;
  if (on) lv_obj_clear_flag(s_teErr, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_teErr, LV_OBJ_FLAG_HIDDEN);
  if (s_teHint) {
    if (on) lv_obj_add_flag(s_teHint, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s_teHint, LV_OBJ_FLAG_HIDDEN);
  }
  s_teErrOn = on;
}
static void teTyped(lv_event_t*) { teShowErr(false); }

void texteditRefuse(const char* msg) {
  if (g_screen != SCR_TEXTEDIT || !s_teErr) { toast(msg); return; }
  s_teRefused = true;
  // A refused SECRET does not stay on screen (security review P1): masked,
  // it still shows its length and, for pwd_show_time, its last character,
  // and /screen.bmp is open while no password is set. Cleared BEFORE the
  // reason is shown, because clearing sends the VALUE_CHANGED that hides it.
  // Anything else stays, to be corrected.
  if (s_teTa && lv_textarea_get_password_mode(s_teTa)) lv_textarea_set_text(s_teTa, "");
  lv_label_set_text(s_teErr, msg);
  teShowErr(true);
}

static void teKbEvent(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_READY) {
    uint32_t seqBefore = s_editSeq;
    static char buf[192];
    strlcpy(buf, lv_textarea_get_text(s_teTa), sizeof(buf));
    s_teRefused = false;
    if (s_teOnSave) s_teOnSave(buf);
    if (s_teRefused) return;                   // refused: stay, text and reason kept
    // if the save callback opened another editor, stay; else return to settings
    if (s_editSeq == seqBefore && g_screen == SCR_TEXTEDIT) uiShow(SCR_SETTINGS);
  } else if (code == LV_EVENT_CANCEL) {
    teCancel();
  }
}

static void teCancelBtn(lv_event_t*) { teCancel(); }
static void teSkipBtn(lv_event_t*) {
  void (*cb)() = s_teFlow.onSkip;
  if (cb) cb();
}


// One line in the strip: fixed width and one line high, so LONG_DOT dots
// rather than wraps into the keyboard (rule 13).
static lv_obj_t* teStripLabel(lv_obj_t* root, const char* text, lv_color_t col) {
  lv_obj_t* h = lv_label_create(root);
  lv_obj_set_size(h, EDIT_HINT_W, lv_font_get_line_height(F_UI15));
  lv_label_set_long_mode(h, LV_LABEL_LONG_DOT);
  lv_label_set_text(h, text);
  lv_obj_set_style_text_font(h, F_UI15, 0);
  lv_obj_set_style_text_color(h, col, 0);
  lv_obj_set_pos(h, EDIT_HINT_X, EDIT_STRIP_Y + EDIT_HINT_DY);
  return h;
}

static void texteditFlowChrome(lv_obj_t* root, const TextEditFlow& flow) {
  s_teHint = flow.hint ? teStripLabel(root, flow.hint, C_IVORY2) : nullptr;
  s_teErr = teStripLabel(root, "", C_RED);           // built hidden, shown on refusal
  lv_obj_add_flag(s_teErr, LV_OBJ_FLAG_HIDDEN);
  s_teErrOn = false;
  if (!flow.onSkip) return;
  lv_obj_t* b = lv_btn_create(root);
  lv_obj_set_size(b, EDIT_SKIP_W, EDIT_SKIP_H);
  lv_obj_set_pos(b, EDIT_FIELD_X + EDIT_FIELD_W - EDIT_SKIP_W, EDIT_STRIP_Y);  // flush with the field
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(b, C_CY, 0);
  lv_obj_set_style_border_opa(b, 140, 0);
  lv_obj_set_style_border_width(b, 1, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_radius(b, R_MD, 0);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, "SKIP");
  lv_obj_set_style_text_font(l, F_UI15, 0);
  lv_obj_set_style_text_color(l, C_CY, 0);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, teSkipBtn, LV_EVENT_CLICKED, NULL);
}

void texteditOpen(const char* title, const char* initial, bool password,
                  void (*onSave)(const char*)) {
  texteditOpenFlow(title, initial, password, onSave, TextEditFlow{});
}

void texteditOpenFlow(const char* title, const char* initial, bool password,
                      void (*onSave)(const char*), const TextEditFlow& flow) {
  s_editSeq++;
  lv_obj_t* root = uiScreenRoot(SCR_TEXTEDIT);
  lv_obj_clean(root);
  s_teOnSave = onSave;
  s_teFlow = flow;

  mkCloseBtn(root, teCancelBtn);               // always an obvious way out

  s_teTitle = lv_label_create(root);
  lv_label_set_text(s_teTitle, title);
  lv_obj_add_style(s_teTitle, &st_microlbl, 0);
  lv_obj_set_style_text_color(s_teTitle, C_CY_SOFT, 0);
  lv_obj_set_pos(s_teTitle, EDIT_TITLE_X, EDIT_TITLE_Y);

  s_teTa = lv_textarea_create(root);
  lv_textarea_set_one_line(s_teTa, true);
  lv_textarea_set_password_mode(s_teTa, password);
  lv_textarea_set_max_length(s_teTa, 160);
  lv_obj_set_size(s_teTa, EDIT_FIELD_W, EDIT_FIELD_H);
  lv_obj_set_pos(s_teTa, EDIT_FIELD_X, EDIT_FIELD_Y);   // clear of the close button
  lv_obj_set_style_bg_color(s_teTa, C_CARD_HI, 0);
  lv_obj_set_style_bg_opa(s_teTa, 150, 0);
  lv_obj_set_style_text_font(s_teTa, F_UI15, 0);
  lv_obj_set_style_text_color(s_teTa, C_IVORY, 0);
  lv_obj_set_style_radius(s_teTa, R_MD, 0);
  // Text LAST, once the field has its size and font. Set first, the cursor
  // was scrolled into view at the default width and the offset kept: the
  // feeder URL opened as "://adsb.local:8080/..." with its scheme cut off.
  lv_textarea_set_text(s_teTa, initial ? initial : "");
  texteditFlowChrome(root, flow);
  lv_obj_add_event_cb(s_teTa, teTyped, LV_EVENT_VALUE_CHANGED, NULL);

  s_teKb = lv_keyboard_create(root);
  lv_obj_set_size(s_teKb, SCR_W, 300);
  lv_obj_align(s_teKb, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_keyboard_set_textarea(s_teKb, s_teTa);
  lv_obj_add_event_cb(s_teKb, teKbEvent, LV_EVENT_READY, NULL);
  lv_obj_add_event_cb(s_teKb, teKbEvent, LV_EVENT_CANCEL, NULL);

  if (g_screen != SCR_TEXTEDIT) uiShow(SCR_TEXTEDIT);
  else lv_scr_load(root);                        // chained editor: instant swap
}

// ============================================================
//  Settings screen build
// ============================================================
static void closeSettings(lv_event_t*) { uiShow(SCR_MAIN); }

void settingsBuild() {
  lv_obj_t* root = uiScreenRoot(SCR_SETTINGS);
  mkTitle(root, "SETTINGS");
  mkCloseBtn(root, closeSettings);

  lv_obj_t* colL = lv_obj_create(root);
  lv_obj_t* colR = lv_obj_create(root);
  for (lv_obj_t* c : {colL, colR}) {
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 364, 352);            // stops clear of the pinned footer
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);
    // Content is taller than the screen — columns scroll vertically.
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    // ON, not AUTO. AUTO shows the bar only *while* scrolling, so a column
    // whose content is cut off looks like a rendering fault until you happen
    // to drag it. The bar is the only thing on this screen saying "more below".
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_ON);
    // remove_style_all() took the theme's scrollbar with it, so MODE_ON drew
    // nothing at all. Give the part its own paint.
    lv_obj_set_style_bg_color(c, C_BORDER, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(c, 70, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(c, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(c, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(c, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_bottom(c, 8, 0);
  }
  lv_obj_set_pos(colL, 24, 74);
  lv_obj_set_pos(colR, 412, 74);

  // ---------- LEFT ----------
  lv_obj_t* g = mkGroup(colL, "LOCATION");
  lv_obj_t* r = mkRow(g, "Coordinates", false);
  s_vCoords = mkChevronValue(r, "--");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, openCoords, LV_EVENT_CLICKED, NULL);

  r = mkRow(g, "Favourites", true);
  lv_obj_t* favBox = lv_obj_create(r);
  lv_obj_remove_style_all(favBox);
  lv_obj_set_size(favBox, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(favBox, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(favBox, 6, 0);
  for (int i = 0; i < AR_MAX_FAVS; i++) {
    lv_obj_t* b = lv_btn_create(favBox);
    lv_obj_set_size(b, 28, 28);
    lv_obj_set_style_radius(b, R_SM, 0);
    lv_obj_set_style_bg_color(b, C_CY, 0);
    lv_obj_set_style_bg_opa(b, 0, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, "+");
    lv_obj_set_style_text_font(l, F_MONO13, 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, favClicked, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    lv_obj_add_event_cb(b, favClicked, LV_EVENT_LONG_PRESSED, (void*)(intptr_t)i);
    s_favBtn[i] = b;
  }

  r = mkRow(g, "Range", true);
  s_vRange = mkChevronValue(r, "--");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, cycleRangeRow, LV_EVENT_CLICKED, NULL);

  g = mkGroup(colL, "DISPLAY");
  r = mkRow(g, "Target labels", false);
  s_swLabels = mkSwitch(r, g_set.showLabels, swLabelsCb);
  r = mkRow(g, "Night mode", true);
  lv_obj_t* nbox = lv_obj_create(r);
  lv_obj_remove_style_all(nbox);
  // Fixed, NOT SIZE_CONTENT. The value label is 100 px and "23:00-06:00"
  // measures 85.9 px in font_micro13, so the text itself fits — it was the
  // SIZE_CONTENT parent under-measuring and clipping its own child, the same
  // failure this file already documents for the "DHCP" -> "CP" bug.
  // 100 label + 10 gap + 40 switch = 150.
  lv_obj_set_size(nbox, 150, 24);
  lv_obj_set_flex_flow(nbox, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(nbox, 10, 0);
  lv_obj_set_flex_align(nbox, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  s_vNight = lv_label_create(nbox);
  lv_obj_set_width(s_vNight, 100);               // fixed: flex under-measure clips
  lv_obj_set_style_text_align(s_vNight, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_font(s_vNight, F_MONO13, 0);
  lv_obj_set_style_text_color(s_vNight, C_IVORY2, 0);
  lv_obj_add_flag(s_vNight, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_vNight, editNight, LV_EVENT_CLICKED, NULL);
  s_swNight = mkSwitch(nbox, g_set.nightEn, swNightCb);
  r = mkRow(g, "Weather strip", true);
  s_swWx = mkSwitch(r, g_set.wxEn, swWxCb);
  r = mkRow(g, "Units", true);
  s_vUnits = mkChevronValue(r, "Metric");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, unitsRow, LV_EVENT_CLICKED, NULL);
  r = mkRow(g, "24-hour clock", true);
  s_sw24h = mkSwitch(r, g_set.clock24, sw24hCb);
  r = mkRow(g, "Time zone", true);
  s_vTz = mkChevronValue(r, "--");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, editTz, LV_EVENT_CLICKED, NULL);

  g = mkGroup(colL, "LAYERS");
  r = mkRow(g, "ISS on radar", false);
  s_swIss = mkSwitch(r, g_set.issEn, swIssCb);
  r = mkRow(g, "Airline logos", true);
  s_swLogo = mkSwitch(r, g_set.logoEn, swLogoCb);
  r = mkRow(g, "Base map", true);
  s_swMap = mkSwitch(r, g_set.mapEn, swMapCb);

  // ---------- RIGHT ----------
  g = mkGroup(colR, "FILTERS");
  // Four chips do not fit beside a key. The row is 336 px wide, the key takes
  // 148, and AIRLINER/LIGHT/HELI/MIL need 224 px of padded label -- LVGL flex
  // overflows rather than shrinking, so the chips were drawn over the word
  // "class" (rule 13, third time). Give them the full width on their own line;
  // they then divide 336 four ways and each target is 78 x 32 with an 8 px
  // halo, which is what a control that silently changes what the radar shows
  // should have had from the start.
  r = mkRow(g, "Aircraft class", false);
  lv_obj_set_height(r, 26);                   // a caption, not a target
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);   // one child: SPACE_BETWEEN centres it
  lv_obj_t* chipBox = lv_obj_create(g);
  lv_obj_remove_style_all(chipBox);
  lv_obj_set_size(chipBox, LV_PCT(100), 40);
  lv_obj_set_style_pad_bottom(chipBox, 7, 0);
  lv_obj_set_flex_flow(chipBox, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(chipBox, 8, 0);
  lv_obj_clear_flag(chipBox, LV_OBJ_FLAG_SCROLLABLE);
  static const char* chipNames[4] = {"AIRLINER", "LIGHT", "HELI", "MIL"};
  for (int i = 0; i < 4; i++) {
    lv_obj_t* b = lv_btn_create(chipBox);
    lv_obj_set_size(b, 0, 40);                // 78 x 40; same reason as the rows
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_pad_hor(b, 0, 0);
    lv_obj_set_style_radius(b, R_SM, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, chipNames[i]);
    lv_obj_set_style_text_font(l, F_MONO11, 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, chipCb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    s_chip[i] = b;
  }
  r = mkRow(g, "Altitude", true);
  s_vAlt = mkChevronValue(r, "any");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, editAlt, LV_EVENT_CLICKED, NULL);
  r = mkRow(g, "Watchlist", true);
  s_vWatch = mkChevronValue(r, "none");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, editWatch, LV_EVENT_CLICKED, NULL);

  g = mkGroup(colR, "NETWORK");
  r = mkRow(g, "Wi-Fi", false);
  s_vWifi = mkChevronValue(r, "--");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, openWifi, LV_EVENT_CLICKED, NULL);
  r = mkRow(g, "IP mode", true);
  s_vIpMode = mkChevronValue(r, "DHCP");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, toggleIpMode, LV_EVENT_CLICKED, NULL);
  r = mkRow(g, "Feeder", true);
  s_vFeed = mkChevronValue(r, "--");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, editFeeder, LV_EVENT_CLICKED, NULL);
  r = mkRow(g, "Home Assistant", true);
  s_swMqtt = mkSwitch(r, g_set.mqttEn, swMqttCb);
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, mqttRowLong, LV_EVENT_LONG_PRESSED, NULL);

  g = mkGroup(colR, "SYSTEM");
  // B6. This guards the WEB CONSOLE and the HTTP API -- authed() in web.cpp
  // is the only reader; no ui_*.cpp ever consults g_set.panelPass. Calling it
  // "Panel password", on the panel, under SYSTEM, next to "Reboot device",
  // told the owner it locked the touchscreen. It does not, and someone could
  // reasonably have made a security decision on that. A real panel lock is a
  // separate feature and deserves a separate name.
  // "Web password", not "Web & API password": the longer one did not fit
  // SET_KEY_W and wrapped. The editor's title still says WEB & API.
  r = mkRow(g, "Web password", false);
  s_vPPass = mkChevronValue(r, "off");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, editPPass, LV_EVENT_CLICKED, NULL);
  r = mkRow(g, "Reboot device", true);
  mkChevronValue(r, "");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, rebootRow, LV_EVENT_CLICKED, NULL);

  // ---------- footer ----------
  lv_obj_t* foot = lv_label_create(root);
  lv_label_set_recolor(foot, true);
  lv_label_set_text(foot,
      "airradar.local  ·  v" AR_VERSION "  ·  #3fb6c8 " AR_REPO_URL "#  ·  by Franco Raso");
  lv_obj_set_style_text_font(foot, F_MONO11, 0);
  lv_obj_set_style_text_color(foot, C_DIM, 0);
  lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, -24);
  s_footIp = lv_label_create(root);
  lv_label_set_text(s_footIp, "");
  lv_obj_set_style_text_font(s_footIp, F_MONO11, 0);
  // The address you cross the room to read was set in the colour theme.h
  // forbids for text (1.99:1) -- while the decorative repo link beside it was
  // perfectly legible. Emphasis swapped.
  lv_obj_set_style_text_color(s_footIp, C_DIM, 0);
  lv_obj_align(s_footIp, LV_ALIGN_BOTTOM_MID, 0, -7);
  // Hairline above the pinned footer so the scrolling columns visibly end.
  lv_obj_t* fh = lv_obj_create(root);
  lv_obj_remove_style_all(fh);
  lv_obj_add_style(fh, &st_hair, 0);
  lv_obj_set_size(fh, SCR_W - 48, 1);
  lv_obj_align(fh, LV_ALIGN_BOTTOM_MID, 0, -44);

  settingsRefresh();
}

// The picked network answered: keep it, and bring up everything that needs it.
static void wifiCommit() {
  WiFi.setSleep(false);                     // rule #2
  g_set.wifiSsid = s_pendSsid;
  g_set.wifiPass = s_pendPass;
  g_prefs.putString("ssid", g_set.wifiSsid);
  g_prefs.putString("pass", g_set.wifiPass);
  g_wifiUp = true;
  configTzTime(g_set.tz.c_str(), "pool.ntp.org", "time.nist.gov");
  webBegin();
  mqttBegin();
  feederKick();
  mapRequestRefresh();
  enrichKickWeather();
  refreshNetworkRows();
  toast("Connected");
  // From the Wi-Fi step only: a connect can finish after NEXT (review C-M1).
  if (uiFirstRunActive()) uiFirstRunEvent(FR_WIFI, FRE_COMPLETED);   // on to location
  else uiShow(SCR_MAIN);
}

// ============================================================
//  Async pump — toast timing, wifi scan/connect state machine
// ============================================================
void settingsPoll(uint32_t nowMs) {
  if (s_toast && (int32_t)(nowMs - s_toastHideAt) >= 0) {   // wrap-safe
    lv_obj_del(s_toast);
    s_toast = nullptr;
  }

  if (s_wf.phase != WFP_IDLE) {
    const int n = (s_wf.phase == WFP_SCANNING) ? WiFi.scanComplete() : WF_SCAN_FAILED;
    const bool up = wifiFlowStaUp(&s_wf, staUp(), WiFi.SSID().c_str(), s_pendSsid.c_str());
    wifiRun(wifiFlowPoll(&s_wf, nowMs, n, up), n);
  }

  // prefill coords when that screen becomes active
  static Screen lastScreen = SCR_MAIN;
  if (g_screen != lastScreen) {
    if (g_screen == SCR_COORDS) coordsPrefill();
    lastScreen = g_screen;
  }
}
