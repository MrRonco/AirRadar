// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_util.h — helpers shared by the behaviour checks (checks.cpp,
// check_settings.cpp). They press the same buttons and send the same
// keyboard events a finger does, through the real ui_*.cpp handlers.
#pragma once
#include <lvgl.h>
#include "../firmware/AirRadar/src/config.h"
#include "../firmware/AirRadar/src/ui/ui.h"

// main.cpp: run act() and refresh; the pixels flushed, their bounding box
// and the areas act() invalidated (either pointer may be null).
long harnessFlushOf(void (*act)(), lv_area_t* box, int* areas);

namespace chk {

extern int s_bad;                         // failed expectations in this check
void expect(bool ok, const char* what);
void tick(uint32_t ms = AR_UI_TICK_MS);   // one UI tick after `ms` of virtual time
void ticks(int n);
bool visible(lv_obj_t* o);                // it and every parent shown
lv_obj_t* findClass(lv_obj_t* o, const lv_obj_class_t* cls);
lv_obj_t* findLabel(lv_obj_t* o, const char* prefix);
lv_obj_t* scr(Screen s);
void click(lv_obj_t* o);
void clickLabel(Screen s, const char* text);   // the object a label sits on
void editorEnter(const char* text);       // type into the editor, press OK
void keyboardClose(Screen s);             // the keyboard's lower-left key
bool closeShown(Screen s);
bool labelShown(Screen s, const char* prefix);
bool captionIs(const char* text);         // the first run's "SETUP n OF m"
const char* editorTitle();
bool onEditor(const char* which);         // ssid password feeder mqtt wifipass
lv_area_t box(lv_obj_t* o);
bool apart(const lv_area_t& a, const lv_area_t& b);
lv_obj_t* parentOf(lv_obj_t* o);
void erase();                             // what a device has after an erase
void coordsEnter(const char* lat, const char* lon);
const char* editorText();
extern const char* const kRefused;
bool refusalHolds(const char* which, const char* typed);
void typeKey(char c);

}  // namespace chk
