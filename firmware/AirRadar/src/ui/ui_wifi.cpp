// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_wifi.cpp — SCR_WIFI: the scan list, the Wi-Fi password and hidden-SSID editors, the connect flow.
// Split out of ui_settings.cpp (v7.4 roadmap item 4); loop context only.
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
#include "ui_set_priv.h"

// Wi-Fi flow: decided by logic/wifi_flow, executed by wifiRun()
static WifiFlow s_wf = {WFP_IDLE, 0, 0, 0, false};
static String   s_pendSsid, s_pendPass;
static lv_obj_t* s_wifiList = nullptr;     // container for scan results
static lv_obj_t* s_wifiMsg  = nullptr;     // "Scanning..." / "Connecting..."
static lv_obj_t* s_wifiClose = nullptr;    // hidden during the first run
static lv_obj_t* s_wifiNext  = nullptr;    // first run only, once a network is stored
static bool      s_wifiFrClose = false, s_wifiFrNext = false;   // change cache
// Its password or network-name editor is the one on SCR_TEXTEDIT. Read only
// while that screen is up, so a stale true can hold the rejoin no longer than
// some other editor stays open (rule 43).
static bool      s_wifiEditing = false;

// Hint copy is ASCII only (font_body18), one line in EDIT_HINT_W.
static const char* const SET_HINT_WIFIPASS =
    "Up to " AR_STR(AR_WIFI_PASS_MAX) " characters. Case matters.";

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
void openWifi(lv_event_t*) { wifiScreenOpen(); }
// Leaving without connecting anywhere: a station stopped for the scan would
// otherwise stay stopped until a reboot, and a connect still in flight is
// abandoned for the stored network (logic/wifi_flow, review S-M1).
static void wifiLeave() {
  s_wifiEditing = false;
  wifiRun(wifiFlowLeave(&s_wf, staUp(), g_set.wifiSsid.length() > 0), 0);
}

static void wifiPassSaved(const char* pass) {
  // The console's limit (web.cpp handleWifi); longer was handed to the radio
  if (!wifiPassValid(pass)) {
    texteditRefuse("Not saved: up to " AR_STR(AR_WIFI_PASS_MAX) " characters");
    return;
  }
  s_pendPass = pass;
  s_wifiEditing = false;
  uiShow(SCR_WIFI);
  wifiRun(wifiFlowConnect(&s_wf, millis()), 0);
}
// The password editor's close (its button or the keyboard's close key). In
// settings it is a way off the Wi-Fi screen. In the first run it is one step
// back, to the list: v7.2.6 sent both to settings, so the keyboard's
// lower-left key skipped Wi-Fi setup altogether.
static void wifiPassCancel() {
  s_wifiEditing = false;
  if (uiFirstRunActive()) { uiShow(SCR_WIFI); return; }
  wifiLeave();
  uiShow(SCR_SETTINGS);
}
static void wifiPassOpen() {
  TextEditFlow flow = {};
  flow.onCancel = wifiPassCancel;
  flow.hint = SET_HINT_WIFIPASS;
  s_wifiEditing = true;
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
  s_wifiEditing = true;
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

// The picked network answered: keep it, and bring up everything that needs it.
static void wifiCommit() {
  WiFi.setSleep(false);                     // rule #2
  s_wifiEditing = false;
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

// The scan and connect state machine, from settingsPoll.
void wifiPoll(uint32_t nowMs) {
  if (s_wf.phase != WFP_IDLE) {
    const int n = (s_wf.phase == WFP_SCANNING) ? WiFi.scanComplete() : WF_SCAN_FAILED;
    const bool up = wifiFlowStaUp(&s_wf, staUp(), WiFi.SSID().c_str(), s_pendSsid.c_str());
    wifiRun(wifiFlowPoll(&s_wf, nowMs, n, up), n);
  }
}

// Rule 43: the app's rejoin (net/wifi_link) holds off while this screen owns
// the station -- a scan or connect in flight, the list up (it may have
// stopped the station to scan), or its own editor up. Decided in
// logic/wifi_flow; the first run's Wi-Fi step is this same screen.
bool wifiScreenOwnsStation() {
  return wifiFlowOwnsStation(&s_wf, g_screen == SCR_WIFI,
                             g_screen == SCR_TEXTEDIT && s_wifiEditing);
}
