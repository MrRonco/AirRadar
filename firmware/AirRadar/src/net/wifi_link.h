// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_link.h — the station's disconnect reasons and the app's own rejoin of
// the stored network (CLAUDE.md rule 43). Loop context, except the counters,
// which are safe to read from any task.
#pragma once
#include <stdint.h>

// setup(), before the first WiFi.begin(): hooks STA_DISCONNECTED.
void wifiLinkHook();
// The static-IP settings, when set, ahead of a begin() (v6's applyStaticIpIfSet).
void applyStaticIpIfSet();
// WiFi.begin() with the stored network: the boot's connect and every rejoin.
// Auto-reconnect on, static IP re-applied. Writes nothing of the app's (no
// g_set, no NVS); the core hands the config to esp_wifi_set_config(), as its
// own reconnect does on every retry.
void wifiBeginStored();
// setup(), after the boot's blocking connect: starts the rejoin's clock.
void wifiLinkArm(uint32_t nowMs, bool linkUp);
// Every loop pass: prints each disconnect, then decides (logic/wifi_rejoin)
// and, when due, rejoins. `stationOwned`: the Wi-Fi screen holds the station.
void wifiLinkLoop(uint32_t nowMs, bool stationOwned);

// /metrics
uint32_t wifiDisconnects();           // STA_DISCONNECTED events since boot
uint8_t  wifiLastDisconnectReason();  // the last one's reason, 0 = none yet
uint32_t wifiRejoinAttempts();        // app rejoin attempts since boot
