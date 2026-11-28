// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ink.cpp — see ink.h. Moved out of check_credit.cpp unchanged, so the
// map credit and the aircraft-data credit are measured the same way.
#include "ink.h"
#include <cmath>
#include <cstring>
#include "../firmware/AirRadar/src/config.h"

lv_obj_t* inkFindLabel(lv_obj_t* o, const char* text) {
  if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), text)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) {
    lv_obj_t* hit = inkFindLabel(lv_obj_get_child(o, i), text);
    if (hit) return hit;
  }
  return nullptr;
}

double inkLuminance(uint16_t c) {
  auto lin = [](int v8) {
    const double v = v8 / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
  };
  const int r = ((c >> 11) & 0x1F) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
  return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}

Box inkBox(const Frame& with, const Frame& without) {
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

double inkPeakContrast(const Frame& with, const Frame& without, int y1, int y2) {
  double best = 1.0;
  for (int y = y1; y <= y2; y++)
    for (int x = 0; x < SCR_W; x++) {
      const size_t i = (size_t)y * SCR_W + x;
      if (with[i] == without[i]) continue;
      const double a = inkLuminance(with[i]), b = inkLuminance(without[i]);
      const double r = (a > b ? a + 0.05 : b + 0.05) / (a > b ? b + 0.05 : a + 0.05);
      if (r > best) best = r;
    }
  return best;
}

double inkFloorContrast(const Frame& with, const Frame& without, const Box& box, int y1,
                        int y2) {
  double ink = 0.0, ground = 0.0;
  for (int y = y1; y <= y2; y++)
    for (int x = box.x1; x <= box.x2; x++) {
      const size_t i = (size_t)y * SCR_W + x;
      const double g = inkLuminance(without[i]);
      if (g > ground) ground = g;
      if (with[i] != without[i] && inkLuminance(with[i]) > ink) ink = inkLuminance(with[i]);
    }
  return (ink + 0.05) / (ground + 0.05);
}
