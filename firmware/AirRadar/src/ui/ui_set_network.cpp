// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_network.cpp — NETWORK (Wi-Fi, IP mode, feeder, MQTT) and WEB ACCESS
// (the Web & API password and the device address).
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

static lv_obj_t *s_vWifi, *s_vIpMode, *s_vFeed, *s_vPPass;
static lv_obj_t *s_swMqtt;
static lv_obj_t *s_vAddr;

// Hint copy is ASCII only (font_body18: 0x20-0x7E, 0xB0, 0xB7)
// and one line in EDIT_HINT_W (608 px); check_settings.cpp tests that it fits.
static const char* const SET_HINT_PPASS =
    AR_STR(AR_PPASS_MIN) "-" AR_STR(AR_PPASS_MAX) " characters. User name: admin. Blank turns it off.";
static const char* const SET_HINT_MQTT = "mqtt://host[:port]. Blank clears it.";
static const char* const SET_HINT_FEED =
    "Your tar1090 or readsb receiver. A bare host gets http://";

// static-IP chained entry
static String s_ipVals[4];
static int    s_ipStep = -1;

void refreshNetworkRows() {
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

// The Home Assistant switch, from settingsRefresh.
void settingsNetworkRefresh() {
  if (g_set.mqttEn) lv_obj_add_state(s_swMqtt, LV_STATE_CHECKED);
  else lv_obj_clear_state(s_swMqtt, LV_STATE_CHECKED);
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

// The text editor's close aborts a chained static-IP entry.
void settingsIpChainAbort() { s_ipStep = -1; }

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
static void swMqttCb(lv_event_t*)   { g_set.mqttEn = swOn(s_swMqtt); settingsSaveNetworkExtras(); mqttRestart(); }

void setBuildNetwork(lv_obj_t* colR) {
  lv_obj_t *g, *r;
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
}

// WEB ACCESS: the password beside the address it is typed at. Both lived
// apart before -- the password under SYSTEM, the address in the footer.
void setBuildWebAccess(lv_obj_t* col) {
  lv_obj_t *g, *r;
  g = mkGroup(col, "WEB ACCESS");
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
  // The address you cross the room to read. The widest, http://255.255.255.255,
  // is 22 micro13 columns and fits SET_VAL_W (--check tabs measures it).
  s_vAddr = mkReading(g, "Address", "offline", true);
}

// On every entry to settings, like the rest of settingsRefresh; it writes
// only when the text changed (rule 8).
void refreshWebAccessRows() {
  char b[40];
  if (g_wifiUp) snprintf(b, sizeof(b), "http://%s", WiFi.localIP().toString().c_str());
  else snprintf(b, sizeof(b), "offline");
  if (strcmp(lv_label_get_text(s_vAddr), b)) lv_label_set_text(s_vAddr, b);
}
