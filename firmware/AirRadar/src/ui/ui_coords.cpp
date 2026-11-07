// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_coords.cpp — SCR_COORDS: the latitude/longitude editor.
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

// coords editor
static lv_obj_t *s_taLat, *s_taLon, *s_coordKb;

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

// Prefill when that screen becomes active, from settingsPoll.
void coordsPoll() {
  // prefill coords when that screen becomes active
  static Screen lastScreen = SCR_MAIN;
  if (g_screen != lastScreen) {
    if (g_screen == SCR_COORDS) coordsPrefill();
    lastScreen = g_screen;
  }
}
