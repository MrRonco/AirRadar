// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_picker.cpp — SCR_PICKER: a scrolling single-choice list.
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
