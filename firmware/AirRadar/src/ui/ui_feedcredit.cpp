// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_feedcredit.cpp — adsb.lol's ODbL credit, while the cloud is the source.
//
// The cloud fallback's data is ODbL 1.0, which asks for a notice wherever it
// is shown; logic/feed_credit decides when one is owed (only on the cloud --
// the owner's decision) and config.h holds the text. The Overview card's
// status line cannot carry it: "CLOUD · 12s" already takes 11 of its 15
// characters. So it is its own label, in the band above that card -- the
// card whose status line says CLOUD -- at config.h FEED_CREDIT_X/Y.
//
// One static label, built hidden at boot. The text is set and the flag
// written only when the answer changes, i.e. when the source flips: rule 8,
// flag writes invalidate even when the flag already had that value.
// It takes the map credit's rank: the meta colour, untracked, full opacity.
// Loop context only, like every other ui_* file.
#include "ui.h"
#include "../logic/feed_credit.h"

static lv_obj_t*   s_lbl  = nullptr;
static const char* s_text = nullptr;   // what the panel shows; nullptr = hidden

void feedCreditBuild(lv_obj_t* parent) {
  s_lbl = lv_label_create(parent);
  lv_obj_set_style_text_font(s_lbl, F_MONO13, 0);
  lv_obj_set_style_text_color(s_lbl, C_MUTE, 0);
  lv_obj_set_style_text_opa(s_lbl, LV_OPA_COVER, 0);
  lv_label_set_text_static(s_lbl, AR_CLOUD_CREDIT);
  lv_obj_set_pos(s_lbl, FEED_CREDIT_X, FEED_CREDIT_Y);
  lv_obj_add_flag(s_lbl, LV_OBJ_FLAG_HIDDEN);
}

void feedCreditUpdate() {
  if (!s_lbl) return;
  const char* want = feedCreditPanel(g_feedIsLocal);
  if (want == s_text) return;          // the source has not flipped
  s_text = want;
  if (want) {
    lv_label_set_text_static(s_lbl, want);
    lv_obj_clear_flag(s_lbl, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(s_lbl, LV_OBJ_FLAG_HIDDEN);
  }
}
