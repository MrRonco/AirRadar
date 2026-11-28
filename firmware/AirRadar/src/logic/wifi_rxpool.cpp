// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wifi_rxpool.cpp — see wifi_rxpool.h (rule 46).
#include "wifi_rxpool.h"
#include <stdio.h>
#include <string.h>

namespace {
uint32_t rd32(const uint8_t* p, size_t off) {
  uint32_t v;
  memcpy(&v, p + off, sizeof v);
  return v;
}
uint16_t rd16(const uint8_t* p, size_t off) {
  uint16_t v;
  memcpy(&v, p + off, sizeof v);
  return v;
}
const size_t kDesc = (size_t)AR_WIFI_EB_RXDYN_TYPE * AR_WIFI_EB_DESC_STRIDE;
const size_t kCnt = (size_t)AR_WIFI_EB_RXDYN_TYPE * AR_WIFI_LMAC_CNT_STRIDE;

// snprintf's result as a whole line or nothing.
size_t whole(char* buf, size_t cap, int n) {
  if (n < 0 || (size_t)n >= cap) {
    buf[0] = '\0';
    return 0;
  }
  return (size_t)n;
}

// The sampler is the only writer; a relaxed atomic load of each field is a
// value it stored (no torn halves), on the device and under the sanitizers.
template <class T>
T ld(const T* p) {
  return __atomic_load_n(p, __ATOMIC_RELAXED);
}
template <class T>
void st(T* p, T v) {
  __atomic_store_n(p, v, __ATOMIC_RELAXED);
}
}  // namespace

WifiRxPlan wifiRxPlan(bool useStaticBuffers) {
  WifiRxPlan p;
  p.setBuffers = !useStaticBuffers;
  p.staticTx = AR_WIFI_ARD_STATIC_TX_BUF;
  p.dynamicTx = AR_WIFI_ARD_DYN_TX_BUF;
  p.txType = AR_WIFI_ARD_TX_BUF_TYPE;
  p.cacheTx = AR_WIFI_ARD_CACHE_TX_BUF;
  p.staticRx = AR_WIFI_ARD_STATIC_RX_BUF;
  p.dynamicRx = AR_WIFI_DYN_RX_BUF;
  p.csi = AR_WIFI_CSI_ENABLE;
  return p;
}

const char* wifiRxVerdictName(WifiRxVerdict v) {
  switch (v) {
    case WRX_HOLDS: return "bound";
    case WRX_DYN: return "dyn";
    case WRX_CSI: return "csi";
    case WRX_LEN: return "len";
    case WRX_LAYOUT: return "layout";
    default: return "unread";
  }
}

int wifiRxStateValue(WifiRxVerdict now, WifiRxVerdict state) {
  if ((int)now >= WRX_STATES) now = WRX_UNREAD;
  return now == state ? 1 : 0;
}

bool wifiRxCtxUsable(int32_t initErr, uintptr_t ctx, size_t len, uintptr_t lo, uintptr_t hi) {
  if (initErr != 0 || ctx == 0 || (ctx & 3u) != 0) return false;
  if (lo >= hi || ctx < lo || ctx >= hi) return false;
  return len <= hi - ctx;              // [ctx, ctx + len) inside, with no wrap
}

bool wifiRxRead(const uint8_t* menucfg, size_t menucfgLen, const uint8_t* txrx, size_t txrxLen,
                const uint8_t* ebDesc, size_t ebDescLen, const uint8_t* lmacCnt,
                size_t lmacCntLen, WifiRxReadback* out) {
  if (!menucfg || !txrx || !ebDesc || !lmacCnt || !out) return false;
  if (menucfgLen < AR_WIFI_MC_BA_WIN + 4) return false;      // the highest field read
  if (txrxLen < AR_WIFI_TXRX_RXLEN + 4) return false;
  if (ebDescLen < kDesc + AR_WIFI_EB_LIMIT + 2) return false;
  if (lmacCntLen < kCnt + AR_WIFI_CNT_FULL + 2) return false;
  WifiRxReadback rb;
  rb.staticRx = rd32(menucfg, AR_WIFI_MC_STATIC_RX);
  rb.dynRxCfg = rd32(menucfg, AR_WIFI_MC_DYN_RX);
  rb.dynTx = rd32(menucfg, AR_WIFI_MC_DYN_TX);
  rb.csi = rd32(menucfg, AR_WIFI_MC_CSI);
  rb.ampduRx = rd32(menucfg, AR_WIFI_MC_AMPDU_RX);
  rb.baWin = rd32(menucfg, AR_WIFI_MC_BA_WIN);
  rb.rxBufLen = rd32(txrx, AR_WIFI_TXRX_RXLEN);
  rb.descType = ebDesc[kDesc + AR_WIFI_EB_TYPE];
  rb.inUse = rd16(ebDesc, kDesc + AR_WIFI_EB_INUSE);
  rb.limit = rd16(ebDesc, kDesc + AR_WIFI_EB_LIMIT);
  rb.noMem = rd16(lmacCnt, kCnt + AR_WIFI_CNT_NOMEM);
  rb.full = rd16(lmacCnt, kCnt + AR_WIFI_CNT_FULL);
  *out = rb;
  return true;
}

WifiRxVerdict wifiRxVerdict(const WifiRxReadback& rb, uint16_t wantDyn, uint32_t wantCsi) {
  if (rb.descType != AR_WIFI_EB_RXDYN_TYPE) return WRX_LAYOUT;
  if (rb.limit != wantDyn) return WRX_DYN;
  if (rb.dynRxCfg != rb.limit) return WRX_LAYOUT;
  if (rb.csi != wantCsi) return WRX_CSI;
  const uint32_t wantLen = wantCsi ? AR_WIFI_RXLEN_CSI : AR_WIFI_RXLEN_NO_CSI;
  if (rb.rxBufLen != wantLen) return WRX_LEN;
  return WRX_HOLDS;
}

size_t wifiRxFormatBoot(char* buf, size_t cap, const WifiRxReadback* rb, int32_t initErr,
                        WifiRxVerdict v) {
  if (!buf || !cap) return 0;
  char err[24] = "";
  if (initErr) snprintf(err, sizeof err, " init 0x%lx", (unsigned long)(uint32_t)initErr);
  char why[24] = "bound";
  if (v != WRX_HOLDS) snprintf(why, sizeof why, "NOT BOUND (%s)", wifiRxVerdictName(v));
  if (!rb)
    return whole(buf, cap, snprintf(buf, cap, "[wifi] rx pool unreadable%s: %s\n", err, why));
  const int n = snprintf(
      buf, cap,
      "[wifi] rx pool %u csi %lu len %lu (static %lu, tx %lu, ampdu rx %lu win %lu)%s: %s\n",
      (unsigned)rb->limit, (unsigned long)rb->csi, (unsigned long)rb->rxBufLen,
      (unsigned long)rb->staticRx, (unsigned long)rb->dynTx, (unsigned long)rb->ampduRx,
      (unsigned long)rb->baWin, err, why);
  return whole(buf, cap, n);
}

void wifiRxStatsInit(WifiRxStats* s, uint16_t full16, uint16_t noMem16) {
  if (!s) return;
  *s = WifiRxStats{0, 0, full16, noMem16, 0, 0, 0};
}

void wifiRxStatsNote(WifiRxStats* s, uint16_t inUse, uint16_t limit, uint16_t full16,
                     uint16_t noMem16) {
  if (!s) return;
  if (limit != s->limit) {
    // A new limit after a known one is a (re-)init, and esf_buf_setup()
    // zeroes the counters with it: re-zero against them rather than read
    // the drop to 0 as 65,535 refusals (code review I3).
    if (s->limit) {
      s->lastFull = full16;
      s->lastNoMem = noMem16;
    }
    st(&s->limit, limit);
  }
  if (inUse > s->peak) st(&s->peak, inUse);
  if (s->limit && inUse >= s->limit) st(&s->atLimitTicks, s->atLimitTicks + 1);
  // Unsigned 16-bit differences: a wrap since the last tick still counts.
  const uint16_t df = (uint16_t)(full16 - s->lastFull);
  const uint16_t dn = (uint16_t)(noMem16 - s->lastNoMem);
  if (df) st(&s->fullTotal, s->fullTotal + df);
  if (dn) st(&s->noMemTotal, s->noMemTotal + dn);
  s->lastFull = full16;
  s->lastNoMem = noMem16;
}

WifiRxStats wifiRxStatsRead(const WifiRxStats* s) {
  WifiRxStats c = WifiRxStats{0, 0, 0, 0, 0, 0, 0};
  if (!s) return c;
  c.limit = ld(&s->limit);
  c.peak = ld(&s->peak);
  c.lastFull = ld(&s->lastFull);
  c.lastNoMem = ld(&s->lastNoMem);
  c.atLimitTicks = ld(&s->atLimitTicks);
  c.fullTotal = ld(&s->fullTotal);
  c.noMemTotal = ld(&s->noMemTotal);
  return c;
}
