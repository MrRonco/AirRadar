// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_services.cpp — see net_services.h.
#include <Arduino.h>
#include "../core/state.h"
#include "../net/feeder.h"
#include "../net/enrich.h"
// Not net/maptiles.h: it includes <lvgl.h>, and every translation unit that
// does adds one more copy of lvgl's lv_obj_style.h:94 warning to a build whose
// warning count is a baseline. The one function needed is declared here; a
// signature that drifted from maptiles.h's would fail at link (C++ mangling),
// not silently.
void mapRequestRefresh();
#include "web.h"
#include "mqtt.h"
#include "net_services.h"

static bool s_started = false;

void netServicesStart() {
  s_started = true;
  configTzTime(g_set.tz.c_str(), "pool.ntp.org", "time.nist.gov");
  webBegin();
  mqttBegin();
  feederKick();
  mapRequestRefresh();
  enrichKickWeather();
}

bool netServicesStarted() { return s_started; }
