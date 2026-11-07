// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_credit.cpp — `--screen credit`: the base-map credit's geometry and
// contrast.
//
// Code review C-M1 (v7.3.0): the credit must be Esri's whole copyrightText,
// which needs two lines in the gutter below the disc. Every expected value
// here is arithmetic on config.h and the font's metrics, worked out BEFORE
// the render (CLAUDE.md rule 27) -- never read back from LVGL -- so a wrong
// layout cannot agree with itself.
//
// Ink is measured by difference: the frame with the credit, against the same
// frame with it hidden, so the map under it can never pass for text.
#include "check_credit.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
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

struct Box { int x1, y1, x2, y2; };

lv_obj_t* findLabel(lv_obj_t* o, const char* text) {
  if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), text)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) {
    lv_obj_t* hit = findLabel(lv_obj_get_child(o, i), text);
    if (hit) return hit;
  }
  return nullptr;
}

// The box the credit must occupy, from config.h alone.
Box expectedBox(const char* text, int* lines) {
  int n = 1, run = 0, widest = 0;
  for (const char* p = text; *p; p++) {
    if (*p == '\n') { n++; run = 0; continue; }
    if (++run > widest) widest = run;
  }
  *lines = n;
  const int w = widest * kAdvancePx, h = n * kLineH;
  const int gutterTop = SCOPE_CY + SCOPE_R;            // first row below the disc
  Box b;
  b.x1 = SCOPE_CX - w / 2;
  b.x2 = b.x1 + w - 1;
  b.y1 = gutterTop + (SCR_H - gutterTop - h) / 2;
  b.y2 = b.y1 + h - 1;
  return b;
}

// WCAG 2 relative luminance of one RGB565 pixel, channels expanded as
// main.cpp's BMP writer does (the same pixels the screenshots show).
double luminance(uint16_t c) {
  auto lin = [](int v8) {
    const double v = v8 / 255.0;
    return v <= 0.04045 ? v / 12.92 : __builtin_pow((v + 0.055) / 1.055, 2.4);
  };
  const int r = ((c >> 11) & 0x1F) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
  return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}

// For rows [y1, y2]: the best contrast any ink pixel reaches against what
// the same pixel shows with the label hidden.
double peakContrast(const std::vector<uint16_t>& with, const std::vector<uint16_t>& without,
                    int y1, int y2) {
  double best = 1.0;
  for (int y = y1; y <= y2; y++)
    for (int x = 0; x < SCR_W; x++) {
      const size_t i = (size_t)y * SCR_W + x;
      if (with[i] == without[i]) continue;
      const double a = luminance(with[i]), b = luminance(without[i]);
      const double r = (a > b ? a + 0.05 : b + 0.05) / (a > b ? b + 0.05 : a + 0.05);
      if (r > best) best = r;
    }
  return best;
}

// The conservative reading: the brightest ink of rows [y1, y2] against the
// BRIGHTEST ground anywhere under the label box in those rows -- what a
// glyph would show if the map's lightest pixel sat right behind it.
double floorContrast(const std::vector<uint16_t>& with, const std::vector<uint16_t>& without,
                     const Box& box, int y1, int y2) {
  double ink = 0.0, ground = 0.0;
  for (int y = y1; y <= y2; y++)
    for (int x = box.x1; x <= box.x2; x++) {
      const size_t i = (size_t)y * SCR_W + x;
      const double g = luminance(without[i]);
      if (g > ground) ground = g;
      if (with[i] != without[i] && luminance(with[i]) > ink) ink = luminance(with[i]);
    }
  return (ink + 0.05) / (ground + 0.05);
}

Box inkBox(const std::vector<uint16_t>& with, const std::vector<uint16_t>& without) {
  Box b = {SCR_W, SCR_H, -1, -1};
  for (int y = 0; y < SCR_H; y++)
    for (int x = 0; x < SCR_W; x++) {
      if (with[(size_t)y * SCR_W + x] == without[(size_t)y * SCR_W + x]) continue;
      if (x < b.x1) b.x1 = x;
      if (x > b.x2) b.x2 = x;
      if (y < b.y1) b.y1 = y;
      if (y > b.y2) b.y2 = y;
    }
  return b;
}
}  // namespace

bool checkCredit(const uint16_t* fb, void (*redraw)()) {
  int bad = 0;
  auto expect = [&bad](bool ok, const char* what) {
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) bad++;
  };
  lv_obj_t* lbl = findLabel(uiScreenRoot(g_screen), AR_TILE_ATTRIB);
  expect(lbl != nullptr, "the credit label carries AR_TILE_ATTRIB");
  if (!lbl) return false;
  int lines = 0;
  const Box want = expectedBox(AR_TILE_ATTRIB, &lines);
  lv_area_t got;
  lv_obj_update_layout(lbl);
  lv_obj_get_coords(lbl, &got);
  printf("  label: %d,%d-%d,%d  expected %d,%d-%d,%d (%d lines)\n", got.x1, got.y1, got.x2,
         got.y2, want.x1, want.y1, want.x2, want.y2, lines);
  expect(got.x1 == want.x1 && got.y1 == want.y1 && got.x2 == want.x2 && got.y2 == want.y2,
         "the label box is the one computed from config.h");

  redraw();
  const std::vector<uint16_t> with(fb, fb + (size_t)SCR_W * SCR_H);
  lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
  redraw();
  const std::vector<uint16_t> without(fb, fb + (size_t)SCR_W * SCR_H);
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
  expect(ink.y1 > discBottom && ink.y2 < SCR_H, "below the disc and on the screen");
  double worst = 1e9;
  for (int l = 0; l < lines; l++) {
    const int y1 = want.y1 + l * kLineH;
    const double c = peakContrast(with, without, y1, y1 + kLineH - 1);
    const double f = floorContrast(with, without, want, y1, y1 + kLineH - 1);
    printf("  line %d: peak ink contrast %.2f:1 against the ground under it, %.2f:1 against "
           "the brightest ground in its box\n", l + 1, c, f);
    if (f < worst) worst = f;
  }
  expect(worst >= kContrastMin, "every line reaches at least 3:1, even on its brightest ground");
  return bad == 0;
}
