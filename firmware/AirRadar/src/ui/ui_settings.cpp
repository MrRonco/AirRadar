// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// ui_settings.cpp — the settings screen's shell: build, refresh, poll.
// The groups, the editors and the Wi-Fi flow live in ui_set_*.cpp,
// ui_wifi.cpp, ui_textedit.cpp, ui_coords.cpp and ui_picker.cpp.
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

static lv_obj_t *s_footIp;

void settingsRefresh() {
  refreshLocationRows();
  refreshNightRow();
  refreshFilterRows();
  refreshFavBtns();
  refreshNetworkRows();
  settingsDisplayRefresh();
  settingsNetworkRefresh();
  if (s_footIp) {
    if (g_wifiUp) {
      char b[40];
      snprintf(b, sizeof(b), "http://%s", WiFi.localIP().toString().c_str());
      lv_label_set_text(s_footIp, b);
    } else lv_label_set_text(s_footIp, "offline");
  }
}

// ============================================================
//  Settings screen build
// ============================================================
static void closeSettings(lv_event_t*) { uiShow(SCR_MAIN); }

void settingsBuild() {
  lv_obj_t* root = uiScreenRoot(SCR_SETTINGS);
  mkTitle(root, "SETTINGS");
  mkCloseBtn(root, closeSettings);

  lv_obj_t* colL = lv_obj_create(root);
  lv_obj_t* colR = lv_obj_create(root);
  for (lv_obj_t* c : {colL, colR}) {
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 364, 352);            // stops clear of the pinned footer
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);
    // Content is taller than the screen — columns scroll vertically.
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    // ON, not AUTO. AUTO shows the bar only *while* scrolling, so a column
    // whose content is cut off looks like a rendering fault until you happen
    // to drag it. The bar is the only thing on this screen saying "more below".
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_ON);
    // remove_style_all() took the theme's scrollbar with it, so MODE_ON drew
    // nothing at all. Give the part its own paint.
    lv_obj_set_style_bg_color(c, C_BORDER, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(c, 70, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(c, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(c, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(c, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_bottom(c, 8, 0);
  }
  lv_obj_set_pos(colL, 24, 74);
  lv_obj_set_pos(colR, 412, 74);

  setBuildLocation(colL);
  setBuildDisplay(colL);
  setBuildLayers(colL);
  setBuildFilters(colR);
  setBuildNetwork(colR);
  setBuildSystem(colR);

  // ---------- footer ----------
  lv_obj_t* foot = lv_label_create(root);
  lv_label_set_recolor(foot, true);
  lv_label_set_text(foot,
      "airradar.local  ·  v" AR_VERSION "  ·  #3fb6c8 " AR_REPO_URL "#  ·  by Franco Raso");
  lv_obj_set_style_text_font(foot, F_MONO11, 0);
  lv_obj_set_style_text_color(foot, C_DIM, 0);
  lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, -24);
  s_footIp = lv_label_create(root);
  lv_label_set_text(s_footIp, "");
  lv_obj_set_style_text_font(s_footIp, F_MONO11, 0);
  // The address you cross the room to read was set in the colour theme.h
  // forbids for text (1.99:1) -- while the decorative repo link beside it was
  // perfectly legible. Emphasis swapped.
  lv_obj_set_style_text_color(s_footIp, C_DIM, 0);
  lv_obj_align(s_footIp, LV_ALIGN_BOTTOM_MID, 0, -7);
  // Hairline above the pinned footer so the scrolling columns visibly end.
  lv_obj_t* fh = lv_obj_create(root);
  lv_obj_remove_style_all(fh);
  lv_obj_add_style(fh, &st_hair, 0);
  lv_obj_set_size(fh, SCR_W - 48, 1);
  lv_obj_align(fh, LV_ALIGN_BOTTOM_MID, 0, -44);

  settingsRefresh();
}

// ============================================================
//  Async pump — toast timing, wifi scan/connect state machine
// ============================================================
void settingsPoll(uint32_t nowMs) {
  toastPoll(nowMs);
  wifiPoll(nowMs);
  coordsPoll();
}
