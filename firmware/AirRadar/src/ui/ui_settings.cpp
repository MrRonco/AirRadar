// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_settings.cpp — the settings screen's shell: tabs, pages, refresh, poll.
// The groups, the editors and the Wi-Fi flow live in ui_set_*.cpp,
// ui_wifi.cpp, ui_textedit.cpp, ui_coords.cpp and ui_picker.cpp.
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

// ============================================================
//  Tabs and pages
// ============================================================
// Four pages, each two cards, all built once at boot; a tab only hides one
// page and shows another. The tab is kept for the rest of the boot: editors
// and the picker come back through uiShow(SCR_SETTINGS), which says nothing
// about where they came from, so resetting here would send someone who just
// saved a feeder URL back to RADAR.
static const int SET_TABS = 4;
static const char* const kTabName[SET_TABS] = {"RADAR", "DISPLAY", "NETWORK", "SYSTEM"};
static lv_obj_t* s_tab[SET_TABS];
static lv_obj_t* s_bar[SET_TABS];      // the selected tab's FORM mark
static lv_obj_t* s_page[SET_TABS];
static int s_cur = -1;

// One tab's two looks. Colour alone would mark it by hue, and the label's
// ivory-against-dim is a lightness step only; the bar is the form.
static void tabStyle(int i, bool on) {
  lv_obj_set_style_text_color(lv_obj_get_child(s_tab[i], 0), on ? C_IVORY : C_DIM, 0);
  if (on) lv_obj_clear_flag(s_bar[i], LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_bar[i], LV_OBJ_FLAG_HIDDEN);
}

// Change-cached (rule 8): the open tab writes nothing at all. A switch
// invalidates two pages' rects and two tabs' label and bar: six calls,
// which LVGL joins into five areas (measured by --check tabs), against
// LV_INV_BUF_SIZE 64 (rule 20). No z-order calls (rule 19).
static void navShow(int i) {
  if (i == s_cur || i < 0 || i >= SET_TABS) return;
  if (s_cur >= 0) {
    lv_obj_add_flag(s_page[s_cur], LV_OBJ_FLAG_HIDDEN);
    tabStyle(s_cur, false);
  }
  lv_obj_clear_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
  tabStyle(i, true);
  s_cur = i;
}
static void tabClicked(lv_event_t* e) {
  navShow((int)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t* mkTab(lv_obj_t* root, int i) {
  lv_obj_t* t = lv_obj_create(root);
  lv_obj_remove_style_all(t);
  lv_obj_set_pos(t, SET_TAB_X + i * SET_TAB_W, CLOSE_BTN_Y);
  lv_obj_set_size(t, SET_TAB_W, SET_TAB_H);
  lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICK_FOCUSABLE);
  lv_obj_t* l = lv_label_create(t);              // child 0: the name
  lv_label_set_text(l, kTabName[i]);
  lv_obj_set_style_text_font(l, F_UI15, 0);
  lv_obj_set_style_text_color(l, C_DIM, 0);
  lv_obj_align(l, LV_ALIGN_CENTER, 0, -8);       // on the title's line
  lv_obj_t* m = lv_obj_create(t);
  lv_obj_remove_style_all(m);
  lv_obj_set_size(m, SET_TAB_BAR_W, SET_TAB_BAR_H);
  lv_obj_set_style_bg_color(m, C_CY, 0);
  lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(m, 2, 0);
  lv_obj_align(m, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_clear_flag(m, LV_OBJ_FLAG_CLICKABLE);   // a tap on the bar is the tab's
  lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(t, tabClicked, LV_EVENT_CLICKED, (void*)(intptr_t)i);
  s_bar[i] = m;
  return t;
}

// A page and its two columns. Nothing scrolls: every page's cards fit the
// 380 px, and --check tabs holds them inside it.
static lv_obj_t* mkBox(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* b = lv_obj_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
  return b;
}
static void mkPage(lv_obj_t* root, int i, lv_obj_t** colL, lv_obj_t** colR) {
  s_page[i] = mkBox(root, SET_PAGE_X, SET_PAGE_Y, SET_PAGE_W, SET_PAGE_H);
  lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
  *colL = mkBox(s_page[i], 0, 0, SET_CARD_W, SET_PAGE_H);
  *colR = mkBox(s_page[i], SET_CARD_W + SET_COL_GAP, 0, SET_CARD_W, SET_PAGE_H);
  for (lv_obj_t* c : {*colL, *colR}) {
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);
  }
}

void settingsRefresh() {
  refreshLocationRows();
  refreshNightRow();
  refreshFilterRows();
  refreshFavBtns();
  refreshNetworkRows();
  settingsDisplayRefresh();
  settingsNetworkRefresh();
  refreshWebAccessRows();
}

// ============================================================
//  Settings screen build
// ============================================================
static void closeSettings(lv_event_t*) { uiShow(SCR_MAIN); }

void settingsBuild() {
  lv_obj_t* root = uiScreenRoot(SCR_SETTINGS);
  mkTitle(root, "SETTINGS");
  mkCloseBtn(root, closeSettings);
  lv_obj_t* col[SET_TABS][2];
  for (int i = 0; i < SET_TABS; i++) {
    s_tab[i] = mkTab(root, i);
    mkPage(root, i, &col[i][0], &col[i][1]);
  }
  setBuildLocation(col[0][0]);
  setBuildFilters(col[0][1]);
  setBuildDisplay(col[1][0]);
  setBuildLayers(col[1][1]);
  setBuildNetwork(col[2][0]);
  setBuildWebAccess(col[2][1]);
  setBuildSystem(col[3][0]);
  setBuildAbout(col[3][1]);
  navShow(0);                                    // the boot default: RADAR
  settingsRefresh();
}

// ============================================================
//  Async pump — toast timing, wifi scan/connect state machine
// ============================================================
void settingsPoll(uint32_t nowMs) {
  toastPoll(nowMs);
  wifiPoll(nowMs);
  coordsPoll();
}
