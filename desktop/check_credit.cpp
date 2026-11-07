// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_credit.cpp — `--screen credit`: the base-map credit's geometry.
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
  return bad == 0;
}
