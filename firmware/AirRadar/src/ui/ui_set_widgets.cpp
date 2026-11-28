// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_widgets.cpp — the toast and the settings row builders.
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

static lv_obj_t* s_toast = nullptr;
static uint32_t  s_toastHideAt = 0;

// ============================================================
//  Toast
// ============================================================
void toast(const char* msg) {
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
lv_obj_t* mkCloseBtn(lv_obj_t* parent, lv_event_cb_t cb) {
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

lv_obj_t* mkTitle(lv_obj_t* parent, const char* upperText) {
  lv_obj_t* t = lv_label_create(parent);
  lv_label_set_text(t, upperText);              // F_L28 is uppercase-only
  lv_obj_set_style_text_font(t, F_L28, 0);
  lv_obj_set_style_text_color(t, C_IVORY, 0);
  lv_obj_set_pos(t, PAGE_PAD, 24);      // was 28 -- three margins across three screens
  return t;
}

lv_obj_t* mkGroup(lv_obj_t* col, const char* title) {
  lv_obj_t* g = lv_obj_create(col);
  lv_obj_remove_style_all(g);
  lv_obj_set_width(g, SET_CARD_W);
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


lv_obj_t* mkRow(lv_obj_t* group, const char* key, bool divider) {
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
lv_obj_t* mkChevronValue(lv_obj_t* row, const char* val) {
  lv_obj_t* box = lv_obj_create(row);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, SET_VAL_W, 24);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(box, 7, 0);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* v = lv_label_create(box);
  lv_obj_set_width(v, SET_VAL_LBL_W);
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

// A row that reads and does nothing: the value takes the value box's width,
// one line high so LONG_DOT can engage, and has no chevron because there is
// nothing to open.
lv_obj_t* mkReading(lv_obj_t* group, const char* key, const char* val, bool divider) {
  lv_obj_t* r = mkRow(group, key, divider);
  lv_obj_t* v = lv_label_create(r);
  lv_obj_set_size(v, SET_VAL_W, lv_font_get_line_height(F_MONO13));
  lv_label_set_text(v, val);
  lv_obj_set_style_text_font(v, F_MONO13, 0);
  lv_obj_set_style_text_color(v, C_IVORY2, 0);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
  return v;
}

lv_obj_t* mkSwitch(lv_obj_t* row, bool on, lv_event_cb_t cb) {
  lv_obj_t* sw = lv_switch_create(row);
  lv_obj_set_size(sw, 40, 22);
  lv_obj_set_style_bg_color(sw, lv_color_hex(0x3a4a5a), 0);
  lv_obj_set_style_bg_color(sw, C_CY, LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(sw, C_INK, LV_PART_KNOB);
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
  return sw;
}

bool swOn(lv_obj_t* sw) { return lv_obj_has_state(sw, LV_STATE_CHECKED); }

// The toast's expiry, from settingsPoll.
void toastPoll(uint32_t nowMs) {
  if (s_toast && (int32_t)(nowMs - s_toastHideAt) >= 0) {   // wrap-safe
    lv_obj_del(s_toast);
    s_toast = nullptr;
  }
}
