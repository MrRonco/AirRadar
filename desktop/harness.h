// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// harness.h — what main.cpp lends a check that measures pixels and repaints.
#pragma once
#include <stdint.h>
#include <lvgl.h>

struct HarnessFb {
  const uint16_t* fb;                 // the harness's copy of the panel
  void (*redraw)();                   // invalidate the screen and refresh now
  // Start counting flushed pixels that fall inside `a` -- the harness
  // analogue of /api/stalls' px, narrowed to one box.
  void (*watch)(const lv_area_t& a);
  long (*watched)();                  // px flushed inside it since watch()
  // The areas the first refresh since watch() was asked to draw, joined
  // areas not counted: what rule 20 counts against LV_INV_BUF_SIZE. -1 if
  // nothing has been flushed since.
  int (*areas)();
};
