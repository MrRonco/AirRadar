// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_cloud_credit.cpp — `--check cloudcredit`: adsb.lol's ODbL credit on
// the panel, shown only while the cloud fallback is the source.
//
// Every expected value is arithmetic on config.h and the font's metrics,
// written BEFORE the panel code existed (CLAUDE.md rule 27), never read back
// from LVGL:
//
//   box   x = CARD_L_X = 12, width 21 glyphs x 8 px = 168 -> x 12..179, the
//         Overview card's own column; y = PW_BANNER_Y + (PW_BANNER_H - 13) / 2
//         = 7, the row the "web console open" banner's text sits on, and 13
//         rows tall -> y 7..19. So 12,7-179,19.
//   clear the Overview card starts at CARD_TOP_Y = 24: 4 rows below the box.
//         The disc's column starts at SCOPE_CX - SCOPE_R = 188: 8 px right
//         of the box. The banner (45 glyphs, 2 x PW_BANNER_PAD, 2 x 1 px
//         border = 382 px, centred) starts at x 209: 29 px clear.
//   ink   inside the box; the brightest ink of the line at least 3:1 against
//         the brightest ground in the box (the map credit's pass value).
//   cache rule 8: while the source holds still, ticks flush 0 px inside the
//         box; a flip repaints it once, and the next ticks flush 0 again.
#include "check_cloud_credit.h"
#include <cstdio>
#include <cstring>
#include "ink.h"
#include "scenarios.h"
#include "Arduino.h"
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/core/state.h"
#include "../firmware/AirRadar/src/ui/ui.h"

void harnessAdvanceMs(uint32_t ms);   // fakes.cpp

namespace {
const int kAdvancePx = 8;             // font_micro13, fixed advance
const int kLineH = 13;                // font_micro13 line_height
const int kBannerClearMin = 20;       // px of air to the banner, at least
const double kContrastMin = 3.0;
const char* const kBannerText = "WEB CONSOLE OPEN \xC2\xB7 SETTINGS \xE2\x80\xBA NETWORK";

int s_bad = 0;
void expect(bool ok, const char* what) {
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) s_bad++;
}

// One UI tick of virtual time, then a refresh NOW: lv_timer_handler skips
// the refresh until its period has elapsed, which would make every
// "flushes nothing" below pass vacuously.
void step() {
  harnessAdvanceMs(AR_UI_TICK_MS);
  uiTick(millis());
  lv_refr_now(nullptr);
}
void steps(int n) { for (int i = 0; i < n; i++) step(); }

Box expectedBox() {
  Box b;
  b.x1 = CARD_L_X;
  b.x2 = b.x1 + (int)strlen(AR_CLOUD_CREDIT) * kAdvancePx - 1;
  b.y1 = PW_BANNER_Y + (PW_BANNER_H - kLineH) / 2;
  b.y2 = b.y1 + kLineH - 1;
  return b;
}

bool hidden(lv_obj_t* o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }

// Ticks with the source held still must not touch the credit's box.
void expectQuiet(const HarnessFb& h, const lv_area_t& box, const char* what) {
  h.watch(box);
  steps(8);                           // 2 s: the CLOUD age ticks over twice
  printf("  held: %ld px flushed inside the box over 8 ticks\n", h.watched());
  expect(h.watched() == 0, what);
}

// The source flips: the box repaints on that tick, and is quiet after it.
void expectFlip(const HarnessFb& h, lv_obj_t* lbl, const lv_area_t& box, bool toLocal) {
  h.watch(box);
  g_feedIsLocal = toLocal;
  step();
  printf("  flip to %s: %ld px flushed inside the box\n", toLocal ? "local" : "cloud",
         h.watched());
  expect(h.watched() > 0, toLocal ? "going local repaints the box" : "going cloud repaints it");
  expect(hidden(lbl) == toLocal, toLocal ? "and hides the credit" : "and shows the credit");
  expectQuiet(h, box, "then nothing more while the source holds");
}

void checkGeometry(const HarnessFb& h, lv_obj_t* lbl, const Box& want) {
  lv_area_t got;
  lv_obj_update_layout(lbl);
  lv_obj_get_coords(lbl, &got);
  printf("  label: %d,%d-%d,%d  expected %d,%d-%d,%d\n", got.x1, got.y1, got.x2, got.y2,
         want.x1, want.y1, want.x2, want.y2);
  expect(got.x1 == want.x1 && got.y1 == want.y1 && got.x2 == want.x2 && got.y2 == want.y2,
         "the label box is the one computed from config.h");

  h.redraw();
  const Frame with(h.fb, h.fb + (size_t)SCR_W * SCR_H);
  lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
  h.redraw();
  const Frame without(h.fb, h.fb + (size_t)SCR_W * SCR_H);
  lv_obj_clear_flag(lbl, LV_OBJ_FLAG_HIDDEN);
  h.redraw();
  const Box ink = inkBox(with, without);
  printf("  ink:   %d,%d-%d,%d  clear: card %d rows, disc column %d px\n", ink.x1, ink.y1,
         ink.x2, ink.y2, CARD_TOP_Y - 1 - ink.y2, SCOPE_CX - SCOPE_R - 1 - ink.x2);
  expect(ink.x2 >= ink.x1, "the credit draws something");
  expect(ink.x1 >= want.x1 && ink.x2 <= want.x2 && ink.y1 >= want.y1 && ink.y2 <= want.y2,
         "all of its ink is inside that box");
  expect(ink.y2 < CARD_TOP_Y, "above the Overview card");
  expect(ink.x2 < SCOPE_CX - SCOPE_R, "left of the disc's column");
  const double f = inkFloorContrast(with, without, want, want.y1, want.y2);
  printf("  contrast: peak %.2f:1 against the ground under it, %.2f:1 against the "
         "brightest ground in its box\n", inkPeakContrast(with, without, want.y1, want.y2), f);
  expect(f >= kContrastMin, "at least 3:1, even on its brightest ground");
}

// The banner shares the band on a device with no password. Show it, measure
// it, put it back.
void checkBanner(const Box& want) {
  const String keep = g_set.panelPass;
  g_set.panelPass = "";
  step();
  lv_obj_t* l = inkFindLabel(uiScreenRoot(SCR_MAIN), kBannerText);
  expect(l && !hidden(lv_obj_get_parent(l)), "the open-console banner is up");
  if (l) {
    lv_area_t b;
    lv_obj_get_coords(lv_obj_get_parent(l), &b);
    printf("  banner: %d,%d-%d,%d  clear of the credit by %d px\n", b.x1, b.y1, b.x2, b.y2,
           b.x1 - want.x2 - 1);
    expect(b.x1 - want.x2 - 1 >= kBannerClearMin, "at least 20 px clear of the banner");
  }
  g_set.panelPass = keep;
  step();
}

// The status line keeps its own job: CLOUD and the age, unchanged.
void checkStatusLine() {
  char want[24];
  snprintf(want, sizeof(want), "CLOUD \xC2\xB7 %lds", (long)((millis() - g_lastGoodApply) / 1000));
  expect(inkFindLabel(uiScreenRoot(SCR_MAIN), want) != nullptr, "the status line still reads "
         "CLOUD and its age");
}
}  // namespace

bool checkCloudCredit(const HarnessFb& h) {
  printf("check cloudcredit\n");
  s_bad = 0;
  scenarioApply(SCN_TYPICAL);         // the local feeder
  steps(2);
  lv_obj_t* lbl = inkFindLabel(uiScreenRoot(SCR_MAIN), AR_CLOUD_CREDIT);
  expect(lbl != nullptr, "the main screen has a label carrying AR_CLOUD_CREDIT");
  if (!lbl) { printf("FAIL cloudcredit\n"); return false; }
  expect(hidden(lbl), "hidden while the local feeder is the source");
  const Box want = expectedBox();
  const lv_area_t box = {(lv_coord_t)want.x1, (lv_coord_t)want.y1, (lv_coord_t)want.x2,
                         (lv_coord_t)want.y2};
  expectQuiet(h, box, "and ticks on the local feeder never touch its box");

  scenarioApply(SCN_CLOUD);
  steps(2);
  expect(!hidden(lbl), "shown while the cloud is the source");
  checkGeometry(h, lbl, want);
  checkBanner(want);
  checkStatusLine();
  expectQuiet(h, box, "ticks on the cloud never touch its box (rule 8)");
  expectFlip(h, lbl, box, true);
  expectFlip(h, lbl, box, false);
  printf("%s cloudcredit\n", s_bad == 0 ? "PASS" : "FAIL");
  return s_bad == 0;
}
