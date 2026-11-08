// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_system.cpp — SYSTEM (reboot and its confirmation) and ABOUT.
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

static void rebootMsgboxCb(lv_event_t* e) {
  lv_obj_t* mb = lv_event_get_current_target(e);
  const char* txt = lv_msgbox_get_active_btn_text(mb);
  if (txt && !strcmp(txt, "Reboot")) {
    enrichRouteCacheFlushNow();     // review M2: keep the routes learned this boot
    delay(150);
    ESP.restart();
  }
  lv_msgbox_close(mb);
}
void confirmReboot(const char* body) {
  static const char* btns[] = {"Reboot", "Cancel", ""};
  lv_obj_t* mb = lv_msgbox_create(NULL, "Apply settings", body, btns, false);
  lv_obj_center(mb);
  lv_obj_add_event_cb(mb, rebootMsgboxCb, LV_EVENT_VALUE_CHANGED, NULL);
}
void rebootRow(lv_event_t*) { confirmReboot("Reboot the device now?"); }

void setBuildSystem(lv_obj_t* col) {
  lv_obj_t* g = mkGroup(col, "SYSTEM");
  lv_obj_t* r = mkRow(g, "Reboot device", false);
  mkChevronValue(r, "");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, rebootRow, LV_EVENT_CLICKED, NULL);
}

// The base map's whole credit, under a key like every row's. The scope
// carries only the short form (AR_TILE_ATTRIB_SHORT); Esri's and OSMF's
// terms accept that because the data sources and the ODbL are findable here
// (config.h). The credit WRAPS to the card's content width (334 px, 41
// micro13 columns: two lines) -- never LONG_DOT, which would rewrite it --
// and the licence sits beneath it as meta (C_MUTE). Static text, built once
// and never written again, so nothing here repaints.
static lv_obj_t* mkWrapped(lv_obj_t* g, const char* text, lv_color_t color) {
  lv_obj_t* l = lv_label_create(g);
  lv_label_set_text_static(l, text);
  lv_obj_set_style_text_font(l, F_MONO13, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_obj_set_width(l, LV_PCT(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}
static void mkMapCredit(lv_obj_t* g) {
  lv_obj_t* h = lv_obj_create(g);
  lv_obj_remove_style_all(h);
  lv_obj_add_style(h, &st_hair, 0);
  lv_obj_set_size(h, LV_PCT(100), 1);
  lv_obj_t* k = lv_label_create(g);
  lv_label_set_text_static(k, "Base map");
  lv_obj_set_style_text_font(k, F_UI15, 0);
  lv_obj_set_style_text_color(k, C_IVORY, 0);
  lv_obj_set_style_pad_top(k, SET_NOTE_PAD_TOP, 0);
  lv_obj_set_style_pad_bottom(k, SET_NOTE_PAD_GAP, 0);
  mkWrapped(g, AR_TILE_ATTRIB_FULL, C_IVORY2);
  mkWrapped(g, AR_TILE_DATA_LICENCE, C_MUTE);
}

// ABOUT: what the footer said, as rows that read rather than act. GitHub is
// the repository's path: the whole AR_REPO_URL is 27 micro13 columns, too
// wide for SET_VAL_W, and "github.com/" is what the key already says.
void setBuildAbout(lv_obj_t* col) {
  lv_obj_t* g = mkGroup(col, "ABOUT");
  mkReading(g, "Version", "v" AR_VERSION, false);
  mkReading(g, "Name", AR_MDNS_NAME ".local", true);
  mkReading(g, "GitHub", AR_REPO_PATH, true);
  mkReading(g, "Made by", AR_AUTHOR, true);
  mkMapCredit(g);
}
