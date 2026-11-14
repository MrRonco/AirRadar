// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_services.cpp — see net_services.h.
#include <Arduino.h>
#include "../core/state.h"
#include "../net/feeder.h"
#include "../net/enrich.h"
#include "../net/map_refresh.h"   // not maptiles.h: no <lvgl.h> here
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
