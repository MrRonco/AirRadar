// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_set_system.cpp — SYSTEM (reboot and its confirmation) and ABOUT.
// Split out of ui_settings.cpp (v7.4 roadmap item 4); loop context only.
#include <WiFi.h>
#include "ui.h"
#include "../core/units.h"
#include "../core/timezones.h"
#include "../core/tracks.h"
#include "../net/feeder.h"
#include "../net/enrich.h"
#include "../net/maptiles.h"
#include "../svc/web.h"
#include "../svc/mqtt.h"
#include "../logic/validate.h"
#include "../logic/wifi_flow.h"
#include "../hal/hal_display.h"
#include "ui_set_priv.h"

static void rebootMsgboxCb(lv_event_t* e) {
  lv_obj_t* mb = lv_event_get_current_target(e);
  const char* txt = lv_msgbox_get_active_btn_text(mb);
  if (txt && !strcmp(txt, "Reboot")) { delay(150); ESP.restart(); }
  lv_msgbox_close(mb);
}
void confirmReboot(const char* body) {
  static const char* btns[] = {"Reboot", "Cancel", ""};
  lv_obj_t* mb = lv_msgbox_create(NULL, "Apply settings", body, btns, false);
  lv_obj_center(mb);
  lv_obj_add_event_cb(mb, rebootMsgboxCb, LV_EVENT_VALUE_CHANGED, NULL);
}
void rebootRow(lv_event_t*) { confirmReboot("Reboot the device now?"); }

void setBuildSystem(lv_obj_t* col) {
  lv_obj_t* g = mkGroup(col, "SYSTEM");
  lv_obj_t* r = mkRow(g, "Reboot device", false);
  mkChevronValue(r, "");
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(r, rebootRow, LV_EVENT_CLICKED, NULL);
}

// ABOUT: what the footer said, as rows that read rather than act. GitHub is
// the repository's path: the whole AR_REPO_URL is 27 micro13 columns, too
// wide for SET_VAL_W, and "github.com/" is what the key already says.
void setBuildAbout(lv_obj_t* col) {
  lv_obj_t* g = mkGroup(col, "ABOUT");
  mkReading(g, "Version", "v" AR_VERSION, false);
  mkReading(g, "Name", AR_MDNS_NAME ".local", true);
  mkReading(g, "GitHub", AR_REPO_PATH, true);
  mkReading(g, "Made by", AR_AUTHOR, true);
}
