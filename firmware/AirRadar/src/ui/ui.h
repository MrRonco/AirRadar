// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui.h — screen construction, navigation and refresh. Loop context only.
//
// Screen inventory (Screen enum in types.h):
//   SCR_MAIN     — scope + cards (ui_scope.cpp + ui_cards.cpp)
//   SCR_SETTINGS — grouped two-column settings (ui_settings.cpp)
//   SCR_WIFI     — scan list + password keyboard (ui_settings.cpp)
//   SCR_COORDS   — lat/lon editor (ui_settings.cpp)
//   SCR_TEXTEDIT — generic single-field editor w/ keyboard (ui_settings.cpp)
//   SCR_PICKER   — generic scrolling single-choice list (ui_settings.cpp)
//
// Pixel spec: see theme.h + config.h geometry. The build target is the
// browser-verified mock; when in doubt match the mock.
#pragma once
#include <lvgl.h>
#include "../core/state.h"
#include "theme.h"

// ---- lifecycle ----
void uiInit();                       // build all screens once (hidden), show MAIN
void uiShow(Screen s);               // switch screens (fade, 220ms)
void uiTick(uint32_t nowMs);         // called every AR_UI_TICK_MS from loop:
                                     //  refresh cards, glide blips, blink emergency
lv_obj_t* uiScreenRoot(Screen s);    // root object of a screen (built by uiInit)

// Advance the range step (dir=+1/-1), persist, kick feeder + map + UI refresh.
void uiCycleRange(int dir);
void uiRangeCommitPoll(uint32_t nowMs);   // deferred NVS write + map refetch
bool uiRangeAtEnd(int dir);               // -1 = smallest, +1 = largest

// ---- main screen (ui_scope.cpp) ----
void scopeBuild(lv_obj_t* parent);   // circular map + rings + blip pool + ISS
void scopeUpdate(uint32_t nowMs);    // sync blips to g_tracks (anim to new pos)
void scopeApplyMapImage();           // re-set map src when mapGeneration() bumps
void scopeRelabelRings();            // force the range numerals to redraw
                                     //  (the km/mi choice changed, not the range)

// ---- main screen cards (ui_cards.cpp) ----
void cardsBuild(lv_obj_t* parent);   // overview, selected, time, settings btn,
                                     //  weather pill, range pill
void cardsUpdate(uint32_t nowMs);

// ---- settings + editors (ui_settings.cpp) ----
void settingsBuild();                // SCR_SETTINGS root
void settingsRefresh();              // re-read g_set into widgets
void wifiScreenBuild();              // SCR_WIFI (scan list; tap -> keyboard)
void wifiScreenOpen();               // start an async scan, then show SCR_WIFI
void coordsScreenBuild();            // SCR_COORDS
void texteditOpen(const char* title, const char* initial, bool password,
                  void (*onSave)(const char* value));   // SCR_TEXTEDIT
// The same editor, for a caller that is not the settings screen. Closing it
// (the close button, or the keyboard's close key) runs onCancel instead of
// returning to settings; a null member keeps the settings behaviour.
struct TextEditFlow {
  void (*onCancel)();
};
void texteditOpenFlow(const char* title, const char* initial, bool password,
                      void (*onSave)(const char* value), const TextEditFlow& flow);
// A scrolling single-choice list. `names` must outlive the screen (a static
// table, not a stack array). `sel` is the currently chosen index, or -1 when
// the stored value is not in the list -- the picker marks nothing in that
// case rather than lying about which row is active.
void pickerOpen(const char* title, const char** names, int count, int sel,
                void (*onPick)(int index));            // SCR_PICKER
void pickerBuild();                                    // called once by uiInit
void settingsPoll(uint32_t nowMs);   // drives async flows (wifi connect spinner);
                                     //  called from uiTick every tick

// ---- help overlay (ui_help.cpp) ----
// A legend for what the display ENCODES (glyph colour/size, dimming, rings,
// dot states) rather than what it already labels. Built hidden at boot.
// ---- ui_notice.cpp ----
// A one-time "updating firmware" card for POST /update, which holds loop() for
// up to AR_WEB_UPLOAD_TOTAL_MS with the panel frozen on its last frame. Built
// hidden by uiInit. uiUpdateNotice(true) shows it and flushes it before
// returning, ONCE; it is never refreshed during the upload (rules 22 and 23).
// false hides it and leaves the repaint to the next tick. Change-cached.
void uiNoticeBuild();
void uiUpdateNotice(bool on);

void helpBuild(lv_obj_t* parent);
void helpToggle();
bool helpVisible();

// ---- night mode ----
// Evaluate quiet hours against local time; returns true if display should be off.
bool uiNightActive();
