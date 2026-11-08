// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_notice.cpp — the one-time "updating firmware" card (R4-C2), on a black
// field.
//
// An authenticated POST /update reads its body inside loop() for up to
// AR_WEB_UPLOAD_TOTAL_MS, so nothing on the panel moves until it ends: the
// clock stops and the traffic freezes, which reads as a hang. This card says
// what is happening instead.
//
// It is drawn ONCE, at the start of the firmware part, and never refreshed:
// every flash write during the upload starves the panel DMA (rules 22 and 23),
// and a repaint competing with it would only add to the shake.
//
// Why the whole screen goes black. A card over the frozen dashboard was not
// enough: the owner photographed an upload in which the WHOLE frame slid
// sideways and wrapped -- side cards, clock, map and the card itself two or
// three times over, offset horizontally, with bands of garbage along the
// scanlines. Those are real framebuffer pixels fetched from the wrong place
// while the flash holds the MSPI bus (no SPI_FLASH_AUTO_SUSPEND in core
// 3.3.10). So the notice makes the framebuffer one uniform black field with
// the card in the middle: a misplaced fetch then mostly lands black on black,
// and only the card can still visibly jitter.
//
// That makes showing it one synchronous lv_refr_now() of the WHOLE screen,
// 800 x 480 = 384,000 px (the flush alone is the ~230 ms rule 20 measured;
// the render under it adds to that, and Serial prints the total), once,
// before the first byte of the image is read -- flush_cb
// returns only after pushImage, so the pixels are in the framebuffer when
// uiUpdateNotice(true) returns. That cost is intended: it is paid before the
// flash is touched, never during. Hiding it (a refused or failed upload) only
// invalidates; the next tick repaints the screen it covered. On success the
// device reboots with the notice still up, which is the right last frame.
//
// It lives on lv_layer_top() so it covers whatever screen is open, and it is
// built hidden at boot, so it costs nothing until an upload starts. The card
// is a child of the field, so one flag shows or hides both (rule 8).
// Loop context only, like every other ui_* file.
#include "ui.h"

// Inside the gap between the two side columns (the scope's 400 px), so it
// sits where the scope was rather than where the cards were.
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

static lv_obj_t* s_field = nullptr;  // full-screen black, the card's parent
static bool      s_on    = false;    // change cache: what the panel shows

static lv_obj_t* fieldBuild() {
  lv_obj_t* f = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(f);         // no border, radius, shadow or padding
  lv_obj_set_size(f, SCR_W, SCR_H);
  lv_obj_set_pos(f, 0, 0);
  lv_obj_set_style_bg_color(f, C_BLACK, 0);
  lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
  lv_obj_clear_flag(f, LV_OBJ_FLAG_SCROLLABLE);
  return f;
}

static void cardBuild(lv_obj_t* parent) {
  lv_obj_t* card = lv_obj_create(parent);
  lv_obj_remove_style_all(card);
  lv_obj_add_style(card, &st_card, 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(card, NTC_PAD, 0);
  lv_obj_set_style_pad_row(card, NTC_GAP, 0);
  lv_obj_set_width(card, NTC_W);
  lv_obj_set_height(card, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_center(card);

  lv_obj_t* t = lv_label_create(card);
  lv_obj_set_style_text_font(t, F_L28, 0);
  lv_obj_set_style_text_color(t, C_CY, 0);
  lv_label_set_text(t, NTC_TITLE);

  lv_obj_t* b = lv_label_create(card);
  lv_obj_set_style_text_font(b, F_UI15, 0);
  lv_obj_set_style_text_color(b, C_IVORY, 0);
  lv_obj_set_width(b, LV_PCT(100));
  lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP);
  lv_label_set_text(b, NTC_BODY);
}

void uiNoticeBuild() {
  if (s_field) return;
  s_field = fieldBuild();
  cardBuild(s_field);
  lv_obj_add_flag(s_field, LV_OBJ_FLAG_HIDDEN);
}

void uiUpdateNotice(bool on) {
  if (!s_field || on == s_on) return;  // rule 8: flag writes invalidate anyway
  s_on = on;
  if (!on) {
    lv_obj_add_flag(s_field, LV_OBJ_FLAG_HIDDEN);
    return;                             // the next tick repaints underneath
  }
  lv_obj_clear_flag(s_field, LV_OBJ_FLAG_HIDDEN);
  // A toast or the first run's caption, created on lv_layer_top() after this
  // was built, would otherwise draw over the field. Rule 19: this invalidates
  // the whole top layer, which is the full-screen refresh about to happen
  // anyway, so it costs nothing extra here.
  lv_obj_move_foreground(s_field);
  lv_obj_update_layout(s_field);        // size it before the one refresh
  // Timed because the cost is more than rule 20's ~230 ms flush: LVGL also
  // renders the whole active screen under the field (lv_refr_get_top_obj
  // searches only the active screen). Rule 21: measure it. HIL item 24
  // records the figure. Loop context, like the call itself.
  const uint32_t t0 = millis();
  lv_refr_now(nullptr);                 // the whole screen, once, before the upload reads
  Serial.printf("[ui] update notice drawn in %lu ms\n", (unsigned long)(millis() - t0));
}
