// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_credit.cpp — `--screen credit`: the base-map credit's geometry and
// contrast.
//
// v7.3.0: the panel carries the short credit, AR_TILE_ATTRIB_SHORT ("Esri ·
// (c) OpenStreetMap"), on ONE line in the gutter below the disc, centred in
// the gap between the cards; the layer's whole copyrightText moved to the
// About card (check_settings.cpp). Every expected value here is arithmetic on
// config.h and the font's metrics, worked out BEFORE the render (CLAUDE.md
// rule 27) -- never read back from LVGL -- so a wrong layout cannot agree
// with itself.
//
// Ink is measured by difference: the frame with the credit, against the same
// frame with it hidden, so the map under it can never pass for text.
#include "check_credit.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "ink.h"
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/ui/ui.h"

namespace {
// font_micro13 (JetBrains Mono Medium, 13 px): a fixed 8 px advance and a
// 13 px line (assets/font_micro13.c line_height), no extra line spacing.
const int kAdvancePx = 8;
const int kLineH = 13;
const int kCardClearMin = 20;     // px of air to either card, at least
// C-M2: the brightest ink of each line against the ground under it, WCAG
// contrast. 3:1 is the code review's pass value, written before the fix;
// at the old opacity it measured 1.45:1.
const double kContrastMin = 3.0;

// The box the credit must occupy, from config.h alone. Columns are counted
// in codepoints, not bytes: the middle dot is two bytes of UTF-8 and one
// 8 px glyph. Centred in the gap between the cards' boxes (x 180-619).
Box expectedBox(const char* text, int* lines) {
  int n = 1, run = 0, widest = 0;
  for (const char* p = text; *p; p++) {
    if (*p == '\n') { n++; run = 0; continue; }
    if (((uint8_t)*p & 0xC0) == 0x80) continue;        // UTF-8 continuation byte
    if (++run > widest) widest = run;
  }
  *lines = n;
  const int w = widest * kAdvancePx, h = n * kLineH;
  const int gutterTop = SCOPE_CY + SCOPE_R;            // first row below the disc
  const int gapX1 = CARD_L_X + CARD_W, gapX2 = CARD_R_X - 1;   // 180, 619
  Box b;
  b.x1 = gapX1 + (gapX2 - gapX1 + 1 - w) / 2;
  b.x2 = b.x1 + w - 1;
  b.y1 = gutterTop + (SCR_H - gutterTop - h) / 2;
  b.y2 = b.y1 + h - 1;
  return b;
}
}  // namespace

bool checkCredit(const uint16_t* fb, void (*redraw)()) {
  int bad = 0;
  auto expect = [&bad](bool ok, const char* what) {
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) bad++;
  };
  lv_obj_t* lbl = inkFindLabel(uiScreenRoot(g_screen), AR_TILE_ATTRIB_SHORT);
  expect(lbl != nullptr, "the credit label carries AR_TILE_ATTRIB_SHORT");
  if (!lbl) return false;
  int lines = 0;
  const Box want = expectedBox(AR_TILE_ATTRIB_SHORT, &lines);
  lv_area_t got;
  lv_obj_update_layout(lbl);
  lv_obj_get_coords(lbl, &got);
  printf("  label: %d,%d-%d,%d  expected %d,%d-%d,%d (%d lines)\n", got.x1, got.y1, got.x2,
         got.y2, want.x1, want.y1, want.x2, want.y2, lines);
  printf("  width %d px over %d line(s), %d px high\n", got.x2 - got.x1 + 1, lines,
         got.y2 - got.y1 + 1);
  expect(lines == 1 && got.y2 - got.y1 + 1 == kLineH, "one line, one micro13 line high (13 px)");
  expect(got.x1 == want.x1 && got.y1 == want.y1 && got.x2 == want.x2 && got.y2 == want.y2,
         "the label box is the one computed from config.h");

  redraw();
  const Frame with(fb, fb + (size_t)SCR_W * SCR_H);
  lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
  redraw();
  const Frame without(fb, fb + (size_t)SCR_W * SCR_H);
  lv_obj_clear_flag(lbl, LV_OBJ_FLAG_HIDDEN);
  redraw();
  const Box ink = inkBox(with, without);
  const int leftCard = CARD_L_X + CARD_W - 1, rightCard = CARD_R_X;   // 179, 620
  const int discBottom = SCOPE_CY + SCOPE_R - 1;                       // 451
  printf("  ink:   %d,%d-%d,%d  clear: left card %d px, right card %d px, disc %d rows, "
         "screen bottom %d rows\n", ink.x1, ink.y1, ink.x2, ink.y2, ink.x1 - leftCard - 1,
         rightCard - ink.x2 - 1, ink.y1 - discBottom - 1, SCR_H - 1 - ink.y2);
  expect(ink.x2 >= ink.x1, "the credit draws something");
  expect(ink.x1 >= want.x1 && ink.x2 <= want.x2 && ink.y1 >= want.y1 && ink.y2 <= want.y2,
         "all of its ink is inside that box");
  expect(ink.x1 - leftCard - 1 >= kCardClearMin && rightCard - ink.x2 - 1 >= kCardClearMin,
         "at least 20 px clear of both cards");
  // Centred: the label box is equally far from both cards, to the pixel the
  // odd remainder allows (glyph side bearings make the INK itself uneven).
  const int boxL = got.x1 - leftCard - 1, boxR = rightCard - got.x2 - 1;
  printf("  box clear: left card %d px, right card %d px\n", boxL, boxR);
  expect(boxL - boxR >= -1 && boxL - boxR <= 1, "centred in the gap between the cards");
  expect(ink.y1 > discBottom && ink.y2 < SCR_H, "below the disc and on the screen");
  double worst = 1e9;
  for (int l = 0; l < lines; l++) {
    const int y1 = want.y1 + l * kLineH;
    const double c = inkPeakContrast(with, without, y1, y1 + kLineH - 1);
    const double f = inkFloorContrast(with, without, want, y1, y1 + kLineH - 1);
    printf("  line %d: peak ink contrast %.2f:1 against the ground under it, %.2f:1 against "
           "the brightest ground in its box\n", l + 1, c, f);
    if (f < worst) worst = f;
  }
  expect(worst >= kContrastMin, "every line reaches at least 3:1, even on its brightest ground");
  return bad == 0;
}
