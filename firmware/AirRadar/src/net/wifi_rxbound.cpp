// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rxbound.cpp — see wifi_rxbound.h (rule 46).
#include "wifi_rxbound.h"
#include <Arduino.h>
#include <Network.h>
#include <WiFi.h>
#include <esp_arduino_version.h>
#include <esp_wifi.h>
#include <sdkconfig.h>
#include <soc/soc.h>
#include "../config.h"

// Every offset in config.h AR_WIFI_* was decoded from this core's prebuilt
// Wi-Fi libraries. On any other core, decode them again first.
static_assert(ESP_ARDUINO_VERSION == ESP_ARDUINO_VERSION_VAL(3, 3, 10),
              "rule 46: re-decode the AR_WIFI_* driver offsets for this core");
// The pool must hold a full mDNS action queue and still leave unicast its
// room (security review M-1): the queue length is the core's sdkconfig, so a
// core that grows it fails here rather than letting mDNS pin the pool.
static_assert(AR_WIFI_DYN_RX_BUF >= CONFIG_MDNS_ACTION_QUEUE_LEN + AR_WIFI_RX_HEADROOM,
              "rule 46: the RX pool no longer clears the mDNS queue plus the headroom");
static_assert(AR_WIFI_DYN_RX_BUF >= 2 * CONFIG_ESP_WIFI_RX_BA_WIN,
              "rule 46: IDF needs at least two block-ack windows of dynamic RX buffers");

// The driver's own state. Global symbols of the prebuilt libraries with no
// header: declared here as bytes, only ever read. pTxRx is a pointer in ROM
// data (esp32s3.rom.ld), set by wdev_data_init() inside esp_wifi_init().
extern "C" {
extern uint8_t g_wifi_menuconfig[];
extern uint8_t g_eb_list_desc[];
extern uint8_t g_lmac_cnt[];
extern void* pTxRx;
}

static WifiRxStats s_stats;                    // written by the sampler only
static bool s_on = false;                      // the layout checked; stats ready
static int32_t s_initErr = 0;
static const size_t kDesc = (size_t)AR_WIFI_EB_RXDYN_TYPE * AR_WIFI_EB_DESC_STRIDE;
static const size_t kCnt = (size_t)AR_WIFI_EB_RXDYN_TYPE * AR_WIFI_LMAC_CNT_STRIDE;

// Nothing at all is read after a failed boot init (code review L1, security
// L-1): pTxRx is then whatever the ROM or the last boot left, and the core
// has initialised the driver its own way. Otherwise pTxRx must point at
// 4-aligned internal DRAM holding the whole context.
static bool readNow(WifiRxReadback* rb) {
  const uintptr_t ctx = (uintptr_t)pTxRx;
  if (!wifiRxCtxUsable(s_initErr, ctx, AR_WIFI_TXRX_BYTES, SOC_DRAM_LOW, SOC_DRAM_HIGH))
    return false;
  return wifiRxRead(g_wifi_menuconfig, AR_WIFI_MENUCONFIG_BYTES, (const uint8_t*)ctx,
                    AR_WIFI_TXRX_BYTES, g_eb_list_desc, AR_WIFI_EB_DESC_BYTES, g_lmac_cnt,
                    AR_WIFI_LMAC_CNT_BYTES, rb);
}

static WifiRxVerdict judge(const WifiRxReadback& rb) {
  return wifiRxVerdict(rb, AR_WIFI_DYN_RX_BUF, AR_WIFI_CSI_ENABLE);
}

// An aligned halfword the Wi-Fi task (core 0) writes: one load.
static uint16_t ld16(const uint8_t* base, size_t off) {
  return __atomic_load_n((const uint16_t*)(base + off), __ATOMIC_RELAXED);
}

// The core's config, field for field (WiFiGeneric.cpp:272-287), but two.
static esp_err_t initDriver() {
  if (!Network.begin()) return ESP_FAIL;       // esp_netif + the event loop, as the core does first
  const WifiRxPlan p = wifiRxPlan(WiFiGenericClass::useStaticBuffers());
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  if (p.setBuffers) {
    cfg.static_tx_buf_num = p.staticTx;
    cfg.dynamic_tx_buf_num = p.dynamicTx;
    cfg.tx_buf_type = p.txType;
    cfg.cache_tx_buf_num = p.cacheTx;
    cfg.static_rx_buf_num = p.staticRx;
  }
  cfg.dynamic_rx_buf_num = p.dynamicRx;        // the core: 32
  cfg.csi_enable = p.csi;                      // the core: WIFI_CSI_ENABLED (1)
  return esp_wifi_init(&cfg);
}

void wifiRxBoundInit() {
  const esp_err_t err = initDriver();
  s_initErr = (int32_t)err;
  WifiRxReadback rb;
  const bool got = readNow(&rb);
  const WifiRxVerdict v = got ? judge(rb) : WRX_UNREAD;
  char line[160];
  const size_t n = wifiRxFormatBoot(line, sizeof line, got ? &rb : nullptr, s_initErr, v);
  if (n) Serial.write((const uint8_t*)line, n);
  // The sampler reads the pool only from the layout it knows.
  if (!got || rb.descType != AR_WIFI_EB_RXDYN_TYPE) return;
  wifiRxStatsInit(&s_stats, rb.full, rb.noMem);
  __atomic_store_n(&s_on, true, __ATOMIC_RELEASE);   // the stats above first
}

void wifiRxBoundSample() {
  if (!__atomic_load_n(&s_on, __ATOMIC_ACQUIRE)) return;
  wifiRxStatsNote(&s_stats, ld16(g_eb_list_desc, kDesc + AR_WIFI_EB_INUSE),
                  ld16(g_eb_list_desc, kDesc + AR_WIFI_EB_LIMIT),
                  ld16(g_lmac_cnt, kCnt + AR_WIFI_CNT_FULL),
                  ld16(g_lmac_cnt, kCnt + AR_WIFI_CNT_NOMEM));
}

WifiRxStatus wifiRxBoundStatus() {
  WifiRxStatus s;
  s.initErr = s_initErr;
  WifiRxReadback rb;
  const bool got = readNow(&rb);
  s.verdict = got ? judge(rb) : WRX_UNREAD;
  s.limit = got ? rb.limit : 0;
  s.stats = wifiRxStatsRead(__atomic_load_n(&s_on, __ATOMIC_ACQUIRE) ? &s_stats : nullptr);
  return s;
}
