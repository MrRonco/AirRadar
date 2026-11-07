// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
#pragma once
#include <lvgl.h>
#include <stdint.h>
#include "logic/map_sched.h"
void                fakeMapBuild();
void                fakeMapSetTint(int lumNum, int lumDen);   // exercise F1's knob
bool                fakeMapLoadRaw(const char* path);         // real ground, see main.cpp --map
uint16_t*           fakeMapBuf();                             // the bezel draws in here
const lv_img_dsc_t* fakeMapImage();
uint32_t            fakeMapGen();
// What the fake image is credited as: the provider's (default), or a kept
// older-recipe file's (main.cpp --legacy-map, code review C-L1).
void                fakeMapSetLegacy(bool legacy);
MapCredit           fakeMapCredit();
