// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rxpool.h — the Wi-Fi RX pool bound (rule 46): what the driver is
// initialised with, whether that is in force, and how full the pool gets.
//
// A field in wifi_init_config_t proves nothing on its own: the prebuilt
// driver could copy it and ignore it. So the verdict is read from the
// driver's own state, where frames are actually allocated (decoded from the
// esp32s3-libs 3.3.10 objects; offsets in config.h):
//   * g_wifi_menuconfig: the copy wifi_menuconfig_init() made of the config;
//   * *pTxRx +0x3b8: the RX frame length wDev_IndicateFrame() allocates;
//   * g_eb_list_desc[7]: the dynamic RX pool's limit and in-use count, the
//     limit esf_buf_alloc_dynamic() enforces;
//   * g_lmac_cnt[7]: that allocator's two refusals, pool full and no memory.
// net/wifi_rxbound hands in byte images of those and owns the IDF types;
// this layer plans, decodes, judges and formats. No Arduino, FreeRTOS or IDF
// include.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../config.h"

// The init config's buffer fields. setBuffers false: the core's
// useStaticBuffers(true), which leaves its six alone; the bound applies
// either way.
struct WifiRxPlan {
  bool setBuffers;
  int staticTx, dynamicTx, txType, cacheTx, staticRx;
  int dynamicRx;
  int csi;
};
WifiRxPlan wifiRxPlan(bool useStaticBuffers);

struct WifiRxReadback {
  uint32_t staticRx;     // config copy: static RX buffers
  uint32_t dynRxCfg;     // config copy: dynamic RX buffers
  uint32_t dynTx;        // config copy: dynamic TX buffers
  uint32_t csi;          // config copy: CSI enable
  uint32_t ampduRx;      // config copy: AMPDU RX enable
  uint32_t baWin;        // config copy: RX block-ack window
  uint32_t rxBufLen;     // the RX frame buffer length the RX path asks for
  uint8_t  descType;     // the type-7 descriptor's own type byte (must be 7)
  uint16_t inUse;        // dynamic RX buffers allocated now
  uint16_t limit;        // the pool's limit (0: none)
  uint16_t noMem;        // refusals: malloc failed (16-bit, wraps)
  uint16_t full;         // refusals: in-use at the limit (16-bit, wraps)
};

enum WifiRxVerdict : uint8_t {
  WRX_HOLDS = 0,         // the pool's limit, CSI and the frame length all as wanted
  WRX_DYN,               // the pool's own limit is not the one wanted
  WRX_CSI,               // CSI is not as wanted in the driver's copy
  WRX_LEN,               // the frame length does not follow CSI
  WRX_LAYOUT,            // the reading does not fit the decoded layout
  WRX_UNREAD,            // no reading at all (or the boot init failed)
};
// How many states there are: /metrics prints one airradar_wifi_rx_state
// series for each, always, so the set of series never changes (code review
// L2), and a dashboard on {state="bound"} reads 0, never "absent".
const int WRX_STATES = WRX_UNREAD + 1;
// The /metrics label: "bound", "dyn", "csi", "len", "layout", "unread".
const char* wifiRxVerdictName(WifiRxVerdict v);
// 1 when `state` is the current verdict `now`, else 0. An out-of-range `now`
// counts as WRX_UNREAD, as its name does.
int wifiRxStateValue(WifiRxVerdict now, WifiRxVerdict state);

// Whether the TxRx context pTxRx points at may be read (security L-1, code
// review L1). pTxRx is a ROM word that a SUCCESSFUL esp_wifi_init() sets, so
// after a failed init (initErr != 0) nothing is read from it, whatever it
// holds. Otherwise it must be non-null, 4-aligned, and all `len` bytes in
// [lo, hi) (net/wifi_rxbound passes SOC_DRAM_LOW and SOC_DRAM_HIGH).
bool wifiRxCtxUsable(int32_t initErr, uintptr_t ctx, size_t len, uintptr_t lo, uintptr_t hi);

// False (and *out untouched) when any source is null or too short to hold
// its fields: no partial reading.
bool wifiRxRead(const uint8_t* menucfg, size_t menucfgLen, const uint8_t* txrx, size_t txrxLen,
                const uint8_t* ebDesc, size_t ebDescLen, const uint8_t* lmacCnt,
                size_t lmacCntLen, WifiRxReadback* out);

// Layout first (the descriptor's type, then the copied config agreeing with
// the pool it set up), so nothing is judged from a misread.
WifiRxVerdict wifiRxVerdict(const WifiRxReadback& rb, uint16_t wantDyn, uint32_t wantCsi);

// The boot line, "[wifi] rx pool ...: bound" or "...: NOT BOUND (<why>)",
// with the init result when it was not ESP_OK. rb null: "unreadable". 0 and
// an empty buffer when it does not fit, never a cut line.
size_t wifiRxFormatBoot(char* buf, size_t cap, const WifiRxReadback* rb, int32_t initErr,
                        WifiRxVerdict v);

// The pool's statistics. ONE writer: the heap trap's sampler (core 1, every
// 1 ms). loop() only reads, through wifiRxStatsRead(), field by field.
struct WifiRxStats {
  uint16_t limit;        // the pool's limit at the last tick (0: none)
  uint16_t peak;         // the most in use since boot
  uint16_t lastFull, lastNoMem;   // the driver's 16-bit counters at the last tick
  uint32_t atLimitTicks; // samples with in-use at the limit
  uint32_t fullTotal;    // frames refused, pool full, since boot (32-bit)
  uint32_t noMemTotal;   // frames refused, no memory, since boot (32-bit)
};
// full16/noMem16: the driver's counters now, which become the zero.
void wifiRxStatsInit(WifiRxStats* s, uint16_t full16, uint16_t noMem16);
// One tick: the pool's in-use count, its limit and the two counters, all as
// the driver holds them now.
void wifiRxStatsNote(WifiRxStats* s, uint16_t inUse, uint16_t limit, uint16_t full16,
                     uint16_t noMem16);
// A copy made of single loads, each a value the writer stored. Null: zeros.
WifiRxStats wifiRxStatsRead(const WifiRxStats* s);
