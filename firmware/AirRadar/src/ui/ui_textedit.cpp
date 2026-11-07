// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_textedit.cpp — SCR_TEXTEDIT: the generic one-field editor and texteditRefuse.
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

static lv_obj_t* s_teTitle = nullptr;
static lv_obj_t* s_teTa    = nullptr;
static lv_obj_t* s_teKb    = nullptr;
static void (*s_teOnSave)(const char*) = nullptr;
static TextEditFlow s_teFlow = {};
static uint32_t s_editSeq = 0;
static lv_obj_t* s_teHint  = nullptr;      // the rule, stated before typing
static lv_obj_t* s_teErr   = nullptr;      // a refusal, in the hint's place
static bool      s_teErrOn = false;        // change cache (rule 8)
static bool      s_teRefused = false;      // set by texteditRefuse() in onSave

// ============================================================
//  Generic text editor
// ============================================================
// The close button and the keyboard's own close key (bottom left, which LVGL
// sends as LV_EVENT_CANCEL) are the same action, and where it goes belongs to
// whoever opened the editor. Most editors belong to settings.
static void teCancel() {
  settingsIpChainAbort();                      // abort any chained flow
  void (*cb)() = s_teFlow.onCancel;
  if (cb) cb();
  else uiShow(SCR_SETTINGS);
}

// Hint or refusal in the strip under the field. Change-cached (rule 8): the
// textarea sends VALUE_CHANGED on every keystroke, and only the first one
// after a refusal has anything to change.
static void teShowErr(bool on) {
  if (on == s_teErrOn || !s_teErr) return;
  if (on) lv_obj_clear_flag(s_teErr, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_teErr, LV_OBJ_FLAG_HIDDEN);
  if (s_teHint) {
    if (on) lv_obj_add_flag(s_teHint, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s_teHint, LV_OBJ_FLAG_HIDDEN);
  }
  s_teErrOn = on;
}
static void teTyped(lv_event_t*) { teShowErr(false); }

void texteditRefuse(const char* msg) {
  if (g_screen != SCR_TEXTEDIT || !s_teErr) { toast(msg); return; }
  s_teRefused = true;
  // A refused SECRET does not stay on screen (security review P1): masked,
  // it still shows its length and, for pwd_show_time, its last character,
  // and /screen.bmp is open while no password is set. Cleared BEFORE the
  // reason is shown, because clearing sends the VALUE_CHANGED that hides it.
  // Anything else stays, to be corrected.
  if (s_teTa && lv_textarea_get_password_mode(s_teTa)) lv_textarea_set_text(s_teTa, "");
  lv_label_set_text(s_teErr, msg);
  teShowErr(true);
}

static void teKbEvent(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_READY) {
    uint32_t seqBefore = s_editSeq;
    static char buf[192];
    strlcpy(buf, lv_textarea_get_text(s_teTa), sizeof(buf));
    s_teRefused = false;
    if (s_teOnSave) s_teOnSave(buf);
    if (s_teRefused) return;                   // refused: stay, text and reason kept
    // if the save callback opened another editor, stay; else return to settings
    if (s_editSeq == seqBefore && g_screen == SCR_TEXTEDIT) uiShow(SCR_SETTINGS);
  } else if (code == LV_EVENT_CANCEL) {
    teCancel();
  }
}

static void teCancelBtn(lv_event_t*) { teCancel(); }
static void teSkipBtn(lv_event_t*) {
  void (*cb)() = s_teFlow.onSkip;
  if (cb) cb();
}


// One line in the strip: fixed width and one line high, so LONG_DOT dots
// rather than wraps into the keyboard (rule 13).
static lv_obj_t* teStripLabel(lv_obj_t* root, const char* text, lv_color_t col) {
  lv_obj_t* h = lv_label_create(root);
  lv_obj_set_size(h, EDIT_HINT_W, lv_font_get_line_height(F_UI15));
  lv_label_set_long_mode(h, LV_LABEL_LONG_DOT);
  lv_label_set_text(h, text);
  lv_obj_set_style_text_font(h, F_UI15, 0);
  lv_obj_set_style_text_color(h, col, 0);
  lv_obj_set_pos(h, EDIT_HINT_X, EDIT_STRIP_Y + EDIT_HINT_DY);
  return h;
}

static void texteditFlowChrome(lv_obj_t* root, const TextEditFlow& flow) {
  s_teHint = flow.hint ? teStripLabel(root, flow.hint, C_IVORY2) : nullptr;
  s_teErr = teStripLabel(root, "", C_RED);           // built hidden, shown on refusal
  lv_obj_add_flag(s_teErr, LV_OBJ_FLAG_HIDDEN);
  s_teErrOn = false;
  if (!flow.onSkip) return;
  lv_obj_t* b = lv_btn_create(root);
  lv_obj_set_size(b, EDIT_SKIP_W, EDIT_SKIP_H);
  lv_obj_set_pos(b, EDIT_FIELD_X + EDIT_FIELD_W - EDIT_SKIP_W, EDIT_STRIP_Y);  // flush with the field
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(b, C_CY, 0);
  lv_obj_set_style_border_opa(b, 140, 0);
  lv_obj_set_style_border_width(b, 1, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_radius(b, R_MD, 0);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, "SKIP");
  lv_obj_set_style_text_font(l, F_UI15, 0);
  lv_obj_set_style_text_color(l, C_CY, 0);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, teSkipBtn, LV_EVENT_CLICKED, NULL);
}

void texteditOpen(const char* title, const char* initial, bool password,
                  void (*onSave)(const char*)) {
  texteditOpenFlow(title, initial, password, onSave, TextEditFlow{});
}

void texteditOpenFlow(const char* title, const char* initial, bool password,
                      void (*onSave)(const char*), const TextEditFlow& flow) {
  s_editSeq++;
  lv_obj_t* root = uiScreenRoot(SCR_TEXTEDIT);
  lv_obj_clean(root);
  s_teOnSave = onSave;
  s_teFlow = flow;

  mkCloseBtn(root, teCancelBtn);               // always an obvious way out

  s_teTitle = lv_label_create(root);
  lv_label_set_text(s_teTitle, title);
  lv_obj_add_style(s_teTitle, &st_microlbl, 0);
  lv_obj_set_style_text_color(s_teTitle, C_CY_SOFT, 0);
  lv_obj_set_pos(s_teTitle, EDIT_TITLE_X, EDIT_TITLE_Y);

  s_teTa = lv_textarea_create(root);
  lv_textarea_set_one_line(s_teTa, true);
  lv_textarea_set_password_mode(s_teTa, password);
  lv_textarea_set_max_length(s_teTa, 160);
  lv_obj_set_size(s_teTa, EDIT_FIELD_W, EDIT_FIELD_H);
  lv_obj_set_pos(s_teTa, EDIT_FIELD_X, EDIT_FIELD_Y);   // clear of the close button
  lv_obj_set_style_bg_color(s_teTa, C_CARD_HI, 0);
  lv_obj_set_style_bg_opa(s_teTa, 150, 0);
  lv_obj_set_style_text_font(s_teTa, F_UI15, 0);
  lv_obj_set_style_text_color(s_teTa, C_IVORY, 0);
  lv_obj_set_style_radius(s_teTa, R_MD, 0);
  // Text LAST, once the field has its size and font. Set first, the cursor
  // was scrolled into view at the default width and the offset kept: the
  // feeder URL opened as "://adsb.local:8080/..." with its scheme cut off.
  lv_textarea_set_text(s_teTa, initial ? initial : "");
  texteditFlowChrome(root, flow);
  lv_obj_add_event_cb(s_teTa, teTyped, LV_EVENT_VALUE_CHANGED, NULL);

  s_teKb = lv_keyboard_create(root);
  lv_obj_set_size(s_teKb, SCR_W, 300);
  lv_obj_align(s_teKb, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_keyboard_set_textarea(s_teKb, s_teTa);
  lv_obj_add_event_cb(s_teKb, teKbEvent, LV_EVENT_READY, NULL);
  lv_obj_add_event_cb(s_teKb, teKbEvent, LV_EVENT_CANCEL, NULL);

  if (g_screen != SCR_TEXTEDIT) uiShow(SCR_TEXTEDIT);
  else lv_scr_load(root);                        // chained editor: instant swap
}
