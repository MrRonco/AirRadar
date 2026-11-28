// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_priv.h — what the settings files share with each other. Not part
// of the UI's API (that is ui.h); loop context only, like every ui_* file.
#pragma once
#include "ui.h"

// ui_set_widgets.cpp: the toast and the row builders
void toast(const char* msg);
void toastPoll(uint32_t nowMs);
lv_obj_t* mkCloseBtn(lv_obj_t* parent, lv_event_cb_t cb);
lv_obj_t* mkTitle(lv_obj_t* parent, const char* upperText);
lv_obj_t* mkGroup(lv_obj_t* col, const char* title);
lv_obj_t* mkRow(lv_obj_t* group, const char* key, bool divider);
lv_obj_t* mkChevronValue(lv_obj_t* row, const char* val);
lv_obj_t* mkReading(lv_obj_t* group, const char* key, const char* val, bool divider);
lv_obj_t* mkSwitch(lv_obj_t* row, bool on, lv_event_cb_t cb);
bool swOn(lv_obj_t* sw);

// ui_set_radar.cpp: LOCATION and FILTERS
void refreshLocationRows();
void refreshFilterRows();
void refreshFavBtns();
void applyNewLocation();             // save, drop the tracks, refetch
void setBuildLocation(lv_obj_t* col);
void setBuildFilters(lv_obj_t* col);

// ui_set_display.cpp: DISPLAY and LAYERS
void refreshNightRow();
void settingsDisplayRefresh();
void setBuildDisplay(lv_obj_t* col);
void setBuildLayers(lv_obj_t* col);

// ui_set_network.cpp: NETWORK and WEB ACCESS
void refreshNetworkRows();
void settingsNetworkRefresh();
void refreshWebAccessRows();
void settingsIpChainAbort();
void setBuildNetwork(lv_obj_t* col);
void setBuildWebAccess(lv_obj_t* col);

// ui_set_system.cpp: SYSTEM and ABOUT
void confirmReboot(const char* body);
void rebootRow(lv_event_t* e);
void setBuildSystem(lv_obj_t* col);
void setBuildAbout(lv_obj_t* col);

// ui_wifi.cpp, ui_coords.cpp
void openWifi(lv_event_t* e);
void wifiPoll(uint32_t nowMs);
void coordsPoll();
