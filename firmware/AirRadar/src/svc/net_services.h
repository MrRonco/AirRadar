// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_services.h — everything that needs a link, as one list (rule 43).
// Loop context only.
#pragma once

// NTP, the web console and mDNS, MQTT, and the map, weather and feeder
// kicks. Runs the whole list on every call -- each member is safe to repeat
// (webBegin is guarded, mqttBegin re-arms, the kicks coalesce) -- and marks
// the services started. Called by setup() when the boot's connect worked,
// by loop() at the first link of a boot that had none, and by the Wi-Fi
// screen's commit, which therefore leaves loop() nothing to repeat.
void netServicesStart();
bool netServicesStarted();
