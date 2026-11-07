// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_radar.cpp — LOCATION and FILTERS: coordinates, favourites, range, class, altitude, watchlist.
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

static lv_obj_t *s_vCoords, *s_vRange, *s_vAlt, *s_vWatch;
static lv_obj_t *s_favBtn[AR_MAX_FAVS];
static lv_obj_t *s_chip[4];   // AIRLINER LIGHT HELI MIL

void refreshLocationRows() {
  char b[36];
  snprintf(b, sizeof(b), "%.3f, %.3f", g_set.homeLat, g_set.homeLon);
  lv_label_set_text(s_vCoords, b);
  snprintf(b, sizeof(b), "%d %s", unitsDistI((float)g_set.rangeKm),
           unitsDistLabel());
  lv_label_set_text(s_vRange, b);
}
void refreshFilterRows() {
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
void refreshFavBtns() {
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

// ============================================================
//  Location actions
// ============================================================
void applyNewLocation() {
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

static void openCoords(lv_event_t*)   { uiShow(SCR_COORDS); }
static void cycleRangeRow(lv_event_t*){ uiCycleRange(+1); refreshLocationRows(); }
static void editAlt(lv_event_t*) {
  char b[24];
  snprintf(b, sizeof(b), "%d-%d", g_set.filtAltLo, g_set.filtAltHi);
  texteditOpen("ALTITUDE LO-HI FT", b, false, saveAltFilter);
}
static void editWatch(lv_event_t*) {
  texteditOpen("WATCHLIST (CSV PREFIXES)", g_set.watchlist.c_str(), false,
               saveWatchlist);
}

static void chipCb(lv_event_t* e) {
  static const uint8_t bits[4] = {FCLS_AIRLINER, FCLS_LIGHT, FCLS_HELI, FCLS_MIL};
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  g_set.filtCls ^= bits[i];
  g_set.filtCls |= FCLS_OTHER;                  // OTHER never filtered off
  settingsSaveFilters();
  refreshFilterRows();
  tracksRebuildOrder();
}

void setBuildLocation(lv_obj_t* colL) {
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
}

void setBuildFilters(lv_obj_t* colR) {
  lv_obj_t *g, *r;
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
}
