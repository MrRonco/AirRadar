// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_display.cpp — DISPLAY and LAYERS: labels, night hours, weather, units, clock, time zone, layer switches.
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

static lv_obj_t *s_vNight, *s_vUnits, *s_vTz;
static lv_obj_t *s_swLabels, *s_swNight, *s_swWx, *s_sw24h,
                *s_swIss, *s_swLogo, *s_swMap;

void refreshNightRow() {
  char b[16];
  snprintf(b, sizeof(b), "%02d:%02d-%02d:%02d",
           g_set.nightFromMin / 60, g_set.nightFromMin % 60,
           g_set.nightToMin / 60, g_set.nightToMin % 60);
  lv_label_set_text(s_vNight, b);
}

// The switches, units and time zone, from settingsRefresh.
void settingsDisplayRefresh() {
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
}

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

static void editNight(lv_event_t*) {
  char b[16];
  snprintf(b, sizeof(b), "%02d:%02d-%02d:%02d",
           g_set.nightFromMin / 60, g_set.nightFromMin % 60,
           g_set.nightToMin / 60, g_set.nightToMin % 60);
  texteditOpen("NIGHT HOURS", b, false, saveNight);
}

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

void setBuildDisplay(lv_obj_t* colL) {
  lv_obj_t *g, *r;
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
}

void setBuildLayers(lv_obj_t* colL) {
  lv_obj_t *g, *r;
  g = mkGroup(colL, "LAYERS");
  r = mkRow(g, "ISS on radar", false);
  s_swIss = mkSwitch(r, g_set.issEn, swIssCb);
  r = mkRow(g, "Airline logos", true);
  s_swLogo = mkSwitch(r, g_set.logoEn, swLogoCb);
  r = mkRow(g, "Base map", true);
  s_swMap = mkSwitch(r, g_set.mapEn, swMapCb);
}
