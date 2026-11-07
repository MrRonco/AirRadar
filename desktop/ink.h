// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ink.h — pixel measurements the credit checks share.
//
// Ink is measured by DIFFERENCE: a frame with a label against the same frame
// with it hidden, so the ground under it can never pass for text. Frames are
// the harness's 800x480 RGB565 copy of the panel.
#pragma once
#include <stdint.h>
#include <vector>
#include <lvgl.h>

typedef std::vector<uint16_t> Frame;

struct Box { int x1, y1, x2, y2; };

// The label whose text is exactly `text`, anywhere under `o`; nullptr if none.
lv_obj_t* inkFindLabel(lv_obj_t* o, const char* text);

// WCAG 2 relative luminance of one RGB565 pixel, channels expanded as
// main.cpp's BMP writer does (the same pixels the screenshots show).
double inkLuminance(uint16_t c);

// The bounding box of every pixel that differs between the two frames;
// x2 < x1 when none does.
Box inkBox(const Frame& with, const Frame& without);

// For rows [y1, y2]: the best contrast any ink pixel reaches against what
// the same pixel shows with the label hidden.
double inkPeakContrast(const Frame& with, const Frame& without, int y1, int y2);

// The conservative reading: the brightest ink of rows [y1, y2] against the
// BRIGHTEST ground anywhere under `box` in those rows -- what a glyph would
// show if the map's lightest pixel sat right behind it.
double inkFloorContrast(const Frame& with, const Frame& without, const Box& box, int y1,
                        int y2);
