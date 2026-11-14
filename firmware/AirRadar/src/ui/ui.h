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
#include "../logic/first_run.h"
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

// ---- main screen: adsb.lol's ODbL credit (ui_feedcredit.cpp) ----
void feedCreditBuild(lv_obj_t* parent);   // hidden label above the Overview card
void feedCreditUpdate();                  // shown only while !g_feedIsLocal;
                                          //  writes only when the source flips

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
// returning to settings; a null member keeps the settings behaviour. onSkip
// adds a SKIP button, and hint a one-line explanation under the field.
struct TextEditFlow {
  void (*onCancel)();
  void (*onSkip)();
  const char* hint;            // must outlive the editor (a literal)
};
void texteditOpenFlow(const char* title, const char* initial, bool password,
                      void (*onSave)(const char* value), const TextEditFlow& flow);
// From inside an editor's onSave: refuse the value. The editor stays open
// with what was typed, and `msg` replaces the hint until the next keystroke
// -- not a 1.8 s toast the owner may never see. Off the editor, it toasts.
void texteditRefuse(const char* msg);
// A scrolling single-choice list. `names` must outlive the screen (a static
// table, not a stack array). `sel` is the currently chosen index, or -1 when
// the stored value is not in the list -- the picker marks nothing in that
// case rather than lying about which row is active.
void pickerOpen(const char* title, const char** names, int count, int sel,
                void (*onPick)(int index));            // SCR_PICKER
void pickerBuild();                                    // called once by uiInit
void settingsPoll(uint32_t nowMs);   // drives async flows (wifi connect spinner);
                                     //  called from uiTick every tick
// Services the first run reuses (ui_settings.cpp). Each refuses through
// texteditRefuse() and returns false without storing anything.
void uiToast(const char* msg);
bool settingsApplyPanelPass(const char* v);   // "" turns the password OFF:
                                              //  a caller with a blank must not
bool settingsApplyFeeder(const char* v);      // trimmed; a bare host gets http://
void settingsFeederShown(char* out, size_t cap);   // the URL, user:pass removed
const char* settingsFeederHint();                  // null unless one was removed
// The Wi-Fi screen's first-run chrome, change-cached: no close button (there
// is no step before Wi-Fi), and NEXT once a network is stored.
void wifiScreenFirstRun(bool inFirstRun, bool canContinue);
// Rule 43: the Wi-Fi screen holds the station (logic/wifi_flow:
// wifiFlowOwnsStation); loop()'s rejoin waits while it does.
bool wifiScreenOwnsStation();

// ---- first run (ui_firstrun.cpp; every decision is logic/first_run) ----
// Wi-Fi -> location -> optional Web & API password -> optional feeder URL ->
// main. Close goes back one step; main, settings and the picker are refused
// until the run ends.
void uiFirstRunBuild();              // the "SETUP n OF m" caption, hidden
void uiFirstRunBegin();              // at boot, after uiInit, before first paint
bool uiFirstRunActive();
// `from` is the step whose screen raised it; an event from any other step is
// ignored (logic/first_run: firstRunNextFrom).
void uiFirstRunEvent(FirstRunStep from, FirstRunEvent ev);
bool uiFirstRunRefuses(Screen s);    // uiShow asks before every switch
void uiFirstRunReshow();             // ...and shows the step instead
void uiFirstRunSync();               // after every switch: caption, Wi-Fi chrome
bool uiLocationSet();                // firstRunLocationSet(home)

// ---- help overlay (ui_help.cpp) ----
// A legend for what the display ENCODES (glyph colour/size, dimming, rings,
// dot states) rather than what it already labels. Built hidden at boot.
// ---- ui_notice.cpp ----
// A one-time "updating firmware" card for POST /update, which holds loop() for
// up to AR_WEB_UPLOAD_TOTAL_MS with the panel frozen. Built hidden by uiInit.
// uiUpdateNotice(true) blacks out the whole screen around the card and
// flushes it before returning, ONCE (a full 800x480 refresh, before the
// upload reads); it is never refreshed during the upload (rules 22 and 23).
// The black field is there because the flash writes starve the panel DMA and
// the panel then shows framebuffer pixels from the wrong place -- photographed
// as the whole dashboard sliding sideways in copies; black lands on black.
// false hides it and leaves the repaint to the next tick. Change-cached.
void uiNoticeBuild();
void uiUpdateNotice(bool on);

void helpBuild(lv_obj_t* parent);
void helpToggle();
bool helpVisible();

// ---- night mode ----
// Evaluate quiet hours against local time; returns true if display should be off.
bool uiNightActive();
