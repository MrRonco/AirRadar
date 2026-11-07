// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_notice.cpp — the one-time "updating firmware" card (R4-C2).
//
// An authenticated POST /update reads its body inside loop() for up to
// AR_WEB_UPLOAD_TOTAL_MS, so nothing on the panel moves until it ends: the
// clock stops and the traffic freezes, which reads as a hang. This card says
// what is happening instead.
//
// It is drawn ONCE, at the start of the firmware part, and never refreshed:
// every flash write during the upload starves the panel DMA (rules 22 and 23),
// and a repaint competing with it would only add to the shake. Showing it is
// one synchronous lv_refr_now() of a card-sized area -- flush_cb returns only
// after pushImage -- so the pixels are in the framebuffer before the first
// byte of the image is read. Hiding it (a refused or failed upload) only
// invalidates; the next tick repaints what it covered. On success the device
// reboots with the card still up, which is the right last frame.
//
// It lives on lv_layer_top() so it covers whatever screen is open, and it is
// built hidden at boot, so it costs nothing until an upload starts.
// Loop context only, like every other ui_* file.
#include "ui.h"

// Inside the gap between the two side columns (the scope's 400 px), so it
// sits over the frozen scope rather than straddling the cards' edges.
static const int NTC_W      = 384;
static const int NTC_PAD    = 24;
static const int NTC_GAP    = 10;   // title to body
static const char* const NTC_TITLE = "UPDATING FIRMWARE";
// ASCII only: body18 covers 0x20-0x7E plus 0xB0 and 0xB7, so no ellipsis.
// "2 minutes" is AR_WEB_UPLOAD_TOTAL_MS, the upload's hard deadline. Nothing
// here promises a restart: a refused upload hides the card and carries on.
static const char* const NTC_BODY =
    "The display is paused while a new image is received. "
    "This can take up to 2 minutes. Do not power off.";

static lv_obj_t* s_card = nullptr;
static bool      s_on   = false;     // change cache: what the panel shows

void uiNoticeBuild() {
  if (s_card) return;
  s_card = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_card);
  lv_obj_add_style(s_card, &st_card, 0);
  // Opaque: the frozen frame underneath is exactly what this replaces.
  lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(s_card, NTC_PAD, 0);
  lv_obj_set_style_pad_row(s_card, NTC_GAP, 0);
  lv_obj_set_width(s_card, NTC_W);
  lv_obj_set_height(s_card, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(s_card, LV_FLEX_FLOW_COLUMN);
  lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_center(s_card);

  lv_obj_t* t = lv_label_create(s_card);
  lv_obj_set_style_text_font(t, F_L28, 0);
  lv_obj_set_style_text_color(t, C_CY, 0);
  lv_label_set_text(t, NTC_TITLE);

  lv_obj_t* b = lv_label_create(s_card);
  lv_obj_set_style_text_font(b, F_UI15, 0);
  lv_obj_set_style_text_color(b, C_IVORY, 0);
  lv_obj_set_width(b, LV_PCT(100));
  lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP);
  lv_label_set_text(b, NTC_BODY);

  lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
}

void uiUpdateNotice(bool on) {
  if (!s_card || on == s_on) return;   // rule 8: flag writes invalidate anyway
  s_on = on;
  if (!on) {
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    return;                             // the next tick repaints underneath
  }
  lv_obj_clear_flag(s_card, LV_OBJ_FLAG_HIDDEN);
  lv_obj_update_layout(s_card);         // size it before the one refresh
  lv_refr_now(nullptr);                 // flushed once, before the upload reads
}
