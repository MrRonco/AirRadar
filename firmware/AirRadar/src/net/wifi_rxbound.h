// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rxbound.h — the Wi-Fi RX pool bound (CLAUDE.md rule 46).
//
// The core's wifiLowLevelInit() (WiFiGeneric.cpp:258-316) builds
// WIFI_INIT_CONFIG_DEFAULT(), forces six buffer fields and calls
// esp_wifi_init(), with no hook in between. esp_wifi_init() returns ESP_OK
// at once when the driver is already up (libesp_wifi wifi_init.c,
// s_wifi_inited). So setup() initialises it first, with the same config and
// the core's overrides except dynamic RX (AR_WIFI_DYN_RX_BUF) and CSI
// (AR_WIFI_CSI_ENABLE); the core's own call then changes nothing, and its
// storage, events and netifs follow as on any boot. If this init fails, the
// core initialises as it always has, and /metrics says so.
//
// Undone by anything that deinitialises Wi-Fi (WiFi.mode(WIFI_OFF),
// WiFi.disconnect(true), WiFi.enableSTA(false)): the core's re-init uses 32
// buffers and CSI on. /metrics reads the driver live, so that shows as
// airradar_wifi_rx_bound 0 with airradar_wifi_rx_state{state="dyn"} 1.
// After a failed boot init nothing is read at all: the state is "unread"
// and airradar_wifi_rx_init_error says why.
#pragma once
#include <stdint.h>
#include "../logic/wifi_rxpool.h"

// setup(): before anything can start Wi-Fi (the first WiFi.mode(), begin()
// or scan; the first-run screen scans). Initialises the driver, reads it
// back, prints one "[wifi] rx pool" line.
void wifiRxBoundInit();
// The heap trap's sampler (svc/heaptrap, core 1, every 1 ms): the pool's
// in-use count, limit and refusal counters into the statistics. Four
// aligned loads; nothing until wifiRxBoundInit() found the layout it knows.
void wifiRxBoundSample();

// /metrics, loop context: the driver read now, and the sampler's statistics.
struct WifiRxStatus {
  WifiRxVerdict verdict;   // from the live reading (WRX_UNREAD: none)
  int32_t initErr;         // the boot's esp_wifi_init() result (0: ESP_OK)
  uint16_t limit;          // the pool's limit now (0 if unread)
  WifiRxStats stats;
};
WifiRxStatus wifiRxBoundStatus();
