// Host tests for logic/wifi_rxpool (rule 46): the Wi-Fi RX pool bound. The
// init plan (Arduino's overrides kept, two changed), the readback of the
// driver's own state at the offsets decoded from esp32s3-libs 3.3.10, the
// verdict that says whether the bound is in force, the boot line, and the
// sampler-owned statistics behind /metrics. The byte images are synthetic,
// built from the same offsets.
#include <string.h>
#include <string>
#include "minitest.h"
#include "logic/wifi_rxpool.h"

namespace {
struct Img {
  uint8_t mc[AR_WIFI_MENUCONFIG_BYTES];
  uint8_t txrx[AR_WIFI_TXRX_BYTES];
  uint8_t eb[AR_WIFI_EB_DESC_BYTES];
  uint8_t cnt[AR_WIFI_LMAC_CNT_BYTES];
};
void put32(uint8_t* p, size_t off, uint32_t v) { memcpy(p + off, &v, 4); }
void put16(uint8_t* p, size_t off, uint16_t v) { memcpy(p + off, &v, 2); }
const size_t kDesc = AR_WIFI_EB_RXDYN_TYPE * AR_WIFI_EB_DESC_STRIDE;
const size_t kCnt = AR_WIFI_EB_RXDYN_TYPE * AR_WIFI_LMAC_CNT_STRIDE;

// The driver as the bound leaves it: 24 dynamic, CSI off.
Img bound() {
  Img m;
  memset(&m, 0, sizeof m);
  put32(m.mc, AR_WIFI_MC_STATIC_RX, 4);
  put32(m.mc, AR_WIFI_MC_DYN_RX, 24);
  put32(m.mc, AR_WIFI_MC_DYN_TX, 32);
  put32(m.mc, AR_WIFI_MC_CSI, 0);
  put32(m.mc, AR_WIFI_MC_AMPDU_RX, 1);
  put32(m.mc, AR_WIFI_MC_BA_WIN, 8);
  put32(m.txrx, AR_WIFI_TXRX_RXLEN, AR_WIFI_RXLEN_NO_CSI);
  m.eb[kDesc + AR_WIFI_EB_TYPE] = AR_WIFI_EB_RXDYN_TYPE;
  put16(m.eb, kDesc + AR_WIFI_EB_INUSE, 2);
  put16(m.eb, kDesc + AR_WIFI_EB_LIMIT, 24);
  return m;
}
// The driver as the core alone leaves it: 32 dynamic, CSI on, 2,212 B frames.
Img arduino() {
  Img m = bound();
  put32(m.mc, AR_WIFI_MC_DYN_RX, 32);
  put16(m.eb, kDesc + AR_WIFI_EB_LIMIT, 32);
  put32(m.mc, AR_WIFI_MC_CSI, 1);
  put32(m.txrx, AR_WIFI_TXRX_RXLEN, AR_WIFI_RXLEN_CSI);
  return m;
}
bool read(const Img& m, WifiRxReadback* rb) {
  return wifiRxRead(m.mc, sizeof m.mc, m.txrx, sizeof m.txrx, m.eb, sizeof m.eb, m.cnt,
                    sizeof m.cnt, rb);
}
WifiRxVerdict judge(const Img& m) {
  WifiRxReadback rb;
  if (!read(m, &rb)) return WRX_UNREAD;
  return wifiRxVerdict(rb, AR_WIFI_DYN_RX_BUF, AR_WIFI_CSI_ENABLE);
}
}  // namespace

// ------------------------------------------------------------------ the plan
TEST(wifi_rxpool_plan_keeps_every_arduino_override_and_changes_two) {
  // The core's values (WiFiGeneric.cpp:280-287), written out here so a
  // drifted constant fails rather than agreeing with itself.
  const WifiRxPlan p = wifiRxPlan(false);
  CHECK(p.setBuffers);
  CHECK_EQ(p.staticTx, 0);
  CHECK_EQ(p.dynamicTx, 32);
  CHECK_EQ(p.txType, 1);
  CHECK_EQ(p.cacheTx, 4);
  CHECK_EQ(p.staticRx, 4);
  CHECK_EQ(p.dynamicRx, 24);
  CHECK_EQ(p.csi, 0);
}

TEST(wifi_rxpool_plan_with_static_buffers_leaves_the_core_fields_alone) {
  // useStaticBuffers(true): the core skips its six; so does the plan. The
  // bound applies either way.
  const WifiRxPlan p = wifiRxPlan(true);
  CHECK(!p.setBuffers);
  CHECK_EQ(p.dynamicRx, 24);
  CHECK_EQ(p.csi, 0);
}

// --------------------------------------------------------------- the reading
TEST(wifi_rxpool_reads_every_field_from_its_driver_offset) {
  Img m = bound();
  put16(m.cnt, kCnt + AR_WIFI_CNT_NOMEM, 3);
  put16(m.cnt, kCnt + AR_WIFI_CNT_FULL, 7);
  WifiRxReadback rb;
  CHECK(read(m, &rb));
  CHECK_EQ(rb.staticRx, 4u);
  CHECK_EQ(rb.dynRxCfg, 24u);
  CHECK_EQ(rb.dynTx, 32u);
  CHECK_EQ(rb.csi, 0u);
  CHECK_EQ(rb.ampduRx, 1u);
  CHECK_EQ(rb.baWin, 8u);
  CHECK_EQ(rb.rxBufLen, (uint32_t)AR_WIFI_RXLEN_NO_CSI);
  CHECK_EQ((int)rb.descType, AR_WIFI_EB_RXDYN_TYPE);
  CHECK_EQ((int)rb.inUse, 2);
  CHECK_EQ((int)rb.limit, 24);
  CHECK_EQ((int)rb.noMem, 3);
  CHECK_EQ((int)rb.full, 7);
}

TEST(wifi_rxpool_a_missing_or_short_source_is_not_a_reading) {
  Img m = bound();
  WifiRxReadback rb;
  memset(&rb, 0xA5, sizeof rb);
  const WifiRxReadback before = rb;
  CHECK(!wifiRxRead(nullptr, sizeof m.mc, m.txrx, sizeof m.txrx, m.eb, sizeof m.eb, m.cnt,
                    sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, nullptr, sizeof m.txrx, m.eb, sizeof m.eb, m.cnt,
                    sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, m.txrx, sizeof m.txrx, nullptr, sizeof m.eb, m.cnt,
                    sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, m.txrx, sizeof m.txrx, m.eb, sizeof m.eb, nullptr,
                    sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, AR_WIFI_MC_BA_WIN + 3, m.txrx, sizeof m.txrx, m.eb, sizeof m.eb, m.cnt,
                    sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, m.txrx, AR_WIFI_TXRX_RXLEN + 3, m.eb, sizeof m.eb, m.cnt,
                    sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, m.txrx, sizeof m.txrx, m.eb, kDesc + AR_WIFI_EB_LIMIT + 1,
                    m.cnt, sizeof m.cnt, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, m.txrx, sizeof m.txrx, m.eb, sizeof m.eb, m.cnt,
                    kCnt + AR_WIFI_CNT_FULL + 1, &rb));
  CHECK(!wifiRxRead(m.mc, sizeof m.mc, m.txrx, sizeof m.txrx, m.eb, sizeof m.eb, m.cnt,
                    sizeof m.cnt, nullptr));
  CHECK(memcmp(&rb, &before, sizeof rb) == 0);   // untouched on every refusal
}

// --------------------------------------------------------------- the verdict
TEST(wifi_rxpool_the_bound_holds_only_when_the_driver_says_so) {
  CHECK_EQ((int)judge(bound()), (int)WRX_HOLDS);
  // The core's own init, as after a later deinit and re-init (review L2):
  // the verdict must turn, not keep reporting what boot set.
  CHECK_EQ((int)judge(arduino()), (int)WRX_DYN);
  WifiRxReadback rb;
  CHECK(read(arduino(), &rb));
  CHECK_EQ((int)wifiRxVerdict(rb, 32, 1), (int)WRX_HOLDS);   // and it reads the core right
}

TEST(wifi_rxpool_each_way_the_setting_can_fail_to_take_is_named) {
  // The config copy took 24 but the pool's own limit did not: exactly what
  // a library that ignored the field would look like.
  Img m = bound();
  put16(m.eb, kDesc + AR_WIFI_EB_LIMIT, 32);
  CHECK_EQ((int)judge(m), (int)WRX_DYN);
  // Read before esf_buf_setup() ran: the .data initial limit, 64.
  m = bound();
  put16(m.eb, kDesc + AR_WIFI_EB_LIMIT, 64);
  CHECK_EQ((int)judge(m), (int)WRX_DYN);
  // CSI off in the copy, but the frame length still CSI's.
  m = bound();
  put32(m.txrx, AR_WIFI_TXRX_RXLEN, AR_WIFI_RXLEN_CSI);
  CHECK_EQ((int)judge(m), (int)WRX_LEN);
  // CSI still on in the driver's copy.
  m = bound();
  put32(m.mc, AR_WIFI_MC_CSI, 1);
  CHECK_EQ((int)judge(m), (int)WRX_CSI);
  // The descriptor at index 7 is not type 7: not the layout decoded, so
  // nothing read from it means anything.
  m = bound();
  m.eb[kDesc + AR_WIFI_EB_TYPE] = 6;
  CHECK_EQ((int)judge(m), (int)WRX_LAYOUT);
  // The copied config disagrees with the pool it set up: layout again.
  m = bound();
  put32(m.mc, AR_WIFI_MC_DYN_RX, 20);
  CHECK_EQ((int)judge(m), (int)WRX_LAYOUT);
}

TEST(wifi_rxpool_verdict_names_match_the_docs) {
  // airradar_wifi_rx_state{state=...}: docs/WEB_CONSOLE.md lists these spellings.
  CHECK_EQ(wifiRxVerdictName(WRX_HOLDS), "bound");
  CHECK_EQ(wifiRxVerdictName(WRX_DYN), "dyn");
  CHECK_EQ(wifiRxVerdictName(WRX_CSI), "csi");
  CHECK_EQ(wifiRxVerdictName(WRX_LEN), "len");
  CHECK_EQ(wifiRxVerdictName(WRX_LAYOUT), "layout");
  CHECK_EQ(wifiRxVerdictName(WRX_UNREAD), "unread");
  CHECK_EQ(wifiRxVerdictName((WifiRxVerdict)99), "unread");
}

// ------------------------------------------------------------- the boot line
TEST(wifi_rxpool_boot_line_carries_the_readback_and_the_verdict) {
  WifiRxReadback rb;
  CHECK(read(bound(), &rb));
  char line[256];
  size_t n = wifiRxFormatBoot(line, sizeof line, &rb, 0, WRX_HOLDS);
  CHECK_EQ(n, strlen(line));
  CHECK_EQ(std::string(line),
           std::string("[wifi] rx pool 24 csi 0 len 1600 (static 4, tx 32, ampdu rx 1 win 8): "
                       "bound\n"));
  n = wifiRxFormatBoot(line, sizeof line, &rb, 0x101, WRX_DYN);
  CHECK_EQ(n, strlen(line));
  CHECK(strstr(line, " init 0x101: NOT BOUND (dyn)\n") != nullptr);
  n = wifiRxFormatBoot(line, sizeof line, nullptr, -1, WRX_UNREAD);
  CHECK_EQ(std::string(line), std::string("[wifi] rx pool unreadable init 0xffffffff: NOT BOUND "
                                          "(unread)\n"));
  CHECK_EQ(n, strlen(line));
}

TEST(wifi_rxpool_a_line_that_does_not_fit_is_not_printed_cut) {
  WifiRxReadback rb;
  CHECK(read(bound(), &rb));
  char small[24];
  CHECK_EQ(wifiRxFormatBoot(small, sizeof small, &rb, 0, WRX_HOLDS), (size_t)0);
  CHECK_EQ(small[0], '\0');
  CHECK_EQ(wifiRxFormatBoot(small, sizeof small, nullptr, 0, WRX_UNREAD), (size_t)0);
  CHECK_EQ(wifiRxFormatBoot(nullptr, 0, &rb, 0, WRX_HOLDS), (size_t)0);
}

// ---------------------------------------------------- the sampler's statistics
TEST(wifi_rxpool_stats_keep_the_peak_and_the_ticks_at_the_limit) {
  WifiRxStats s;
  wifiRxStatsInit(&s, 0, 0);
  wifiRxStatsNote(&s, 3, 16, 0, 0);
  wifiRxStatsNote(&s, 11, 16, 0, 0);
  wifiRxStatsNote(&s, 5, 16, 0, 0);
  CHECK_EQ((int)s.peak, 11);
  CHECK_EQ(s.atLimitTicks, 0u);
  wifiRxStatsNote(&s, 16, 16, 0, 0);
  wifiRxStatsNote(&s, 16, 16, 0, 0);
  wifiRxStatsNote(&s, 17, 16, 0, 0);              // never above the limit, but if so, at it
  CHECK_EQ(s.atLimitTicks, 3u);
  CHECK_EQ((int)s.peak, 17);
  // The limit is the driver's, read each tick: a later re-init with 32
  // moves it, and "at the limit" follows.
  wifiRxStatsNote(&s, 16, 32, 0, 0);
  CHECK_EQ(s.atLimitTicks, 3u);
  CHECK_EQ((int)s.limit, 32);
  wifiRxStatsNote(&s, 32, 32, 0, 0);
  CHECK_EQ(s.atLimitTicks, 4u);
  // No limit (0): never "at" it.
  WifiRxStats none;
  wifiRxStatsInit(&none, 0, 0);
  wifiRxStatsNote(&none, 40, 0, 0, 0);
  CHECK_EQ(none.atLimitTicks, 0u);
  wifiRxStatsNote(nullptr, 1, 16, 0, 0);          // a null tracker is ignored
  wifiRxStatsInit(nullptr, 0, 0);
}

TEST(wifi_rxpool_stats_extend_the_drivers_16_bit_refusal_counters) {
  // g_lmac_cnt counts in 16 bits; /metrics counters must not wrap at 65,535.
  WifiRxStats s;
  wifiRxStatsInit(&s, 65530, 10);         // whatever boot found is the zero
  CHECK_EQ(s.fullTotal, 0u);
  CHECK_EQ(s.noMemTotal, 0u);
  wifiRxStatsNote(&s, 0, 16, 65535, 10);
  CHECK_EQ(s.fullTotal, 5u);
  wifiRxStatsNote(&s, 0, 16, 4, 12);              // wrapped: 65535 -> 4 is 5 more
  CHECK_EQ(s.fullTotal, 10u);
  CHECK_EQ(s.noMemTotal, 2u);
  wifiRxStatsNote(&s, 0, 16, 4, 12);              // unchanged: nothing added
  CHECK_EQ(s.fullTotal, 10u);
  CHECK_EQ(s.noMemTotal, 2u);
}

TEST(wifi_rxpool_stats_are_only_ever_written_by_their_one_writer) {
  // Review L1 (the bench copy): loop() read the struct while the sampler
  // wrote it, and then reset its window. The release keeps no window and
  // loop() writes nothing: wifiRxStatsRead() is a field-by-field load, so
  // each value is one the sampler stored, and no reset can lose a tick.
  WifiRxStats s;
  wifiRxStatsInit(&s, 0, 0);
  wifiRxStatsNote(&s, 9, 16, 3, 1);
  const WifiRxStats copy = wifiRxStatsRead(&s);
  CHECK_EQ((int)copy.peak, 9);
  CHECK_EQ(copy.fullTotal, 3u);
  CHECK_EQ(copy.noMemTotal, 1u);
  CHECK_EQ((int)copy.limit, 16);
  CHECK_EQ((int)s.peak, 9);                   // reading changed nothing
  wifiRxStatsNote(&s, 4, 16, 3, 1);
  CHECK_EQ((int)s.peak, 9);
  const WifiRxStats zero = wifiRxStatsRead(nullptr);
  CHECK_EQ((int)zero.peak, 0);
  CHECK_EQ(zero.fullTotal, 0u);
}

// ------------------------------------------------ the size (security M-1)
TEST(wifi_rxpool_the_pool_sits_above_the_mdns_queue_with_room_for_unicast) {
  // investigate-rx-blocks §8.5 (private working notes, not published): the
  // mDNS component's action queue
  // (CONFIG_MDNS_ACTION_QUEUE_LEN, 16 in the 3.3.10 sdkconfig; the device
  // build static_asserts the same sum against the real value) holds a frame
  // per slot, and a full queue drops the rest at once. With 16 buffers a
  // full queue, benign or a LAN host's flood, pinned the whole pool. The
  // headroom is what must still fit beside it: 1-2 frames in mDNS's hand, a
  // feeder window (TCP_WND / TCP_MSS = 4) and the route socket (1).
  CHECK_EQ(AR_WIFI_RX_HEADROOM, 2 + 4 + 1);
  CHECK(AR_WIFI_DYN_RX_BUF >= 16 + AR_WIFI_RX_HEADROOM);
  CHECK_EQ(AR_WIFI_DYN_RX_BUF, 24);
  // IDF's own floor: twice the block-ack window (8).
  CHECK(AR_WIFI_DYN_RX_BUF >= 2 * 8);
}

// ------------------------------------- the TxRx context pointer (security L-1)
TEST(wifi_rxpool_the_txrx_context_is_read_only_after_a_good_init_and_inside_dram) {
  // pTxRx is a ROM word that wdev_data_init() sets during a SUCCESSFUL
  // esp_wifi_init(): after a failed one it is whatever the ROM or the last
  // boot left (code review L1, security L-1), so nothing is read from it.
  const uintptr_t lo = 0x3FC88000u, hi = 0x3FD00000u;   // SOC_DRAM_LOW/HIGH (S3)
  const uintptr_t ctx = 0x3FC9947Cu;                     // TxRxCxt in the RC10+bound ELF
  CHECK(wifiRxCtxUsable(0, ctx, AR_WIFI_TXRX_BYTES, lo, hi));
  CHECK(!wifiRxCtxUsable(0x101, ctx, AR_WIFI_TXRX_BYTES, lo, hi));   // init failed
  CHECK(!wifiRxCtxUsable(-1, ctx, AR_WIFI_TXRX_BYTES, lo, hi));
  CHECK(!wifiRxCtxUsable(0, 0, AR_WIFI_TXRX_BYTES, lo, hi));         // null
  CHECK(!wifiRxCtxUsable(0, ctx + 2, AR_WIFI_TXRX_BYTES, lo, hi));   // not 4-aligned
  CHECK(!wifiRxCtxUsable(0, 0x3C000000u, AR_WIFI_TXRX_BYTES, lo, hi));  // flash, not DRAM
  CHECK(!wifiRxCtxUsable(0, lo - 4, AR_WIFI_TXRX_BYTES, lo, hi));    // starts below
  CHECK(wifiRxCtxUsable(0, lo, AR_WIFI_TXRX_BYTES, lo, hi));         // the first word
  CHECK(wifiRxCtxUsable(0, hi - AR_WIFI_TXRX_BYTES, AR_WIFI_TXRX_BYTES, lo, hi));  // ends at the top
  CHECK(!wifiRxCtxUsable(0, hi - AR_WIFI_TXRX_BYTES + 4, AR_WIFI_TXRX_BYTES, lo, hi));  // runs past
  CHECK(!wifiRxCtxUsable(0, (uintptr_t)-4, AR_WIFI_TXRX_BYTES, 0, (uintptr_t)-1));  // no wrap
  CHECK(!wifiRxCtxUsable(0, ctx, AR_WIFI_TXRX_BYTES, hi, lo));       // an empty range
}

// ---------------------------------------- the /metrics states (code review L2)
TEST(wifi_rxpool_every_state_is_listed_so_the_series_set_never_changes) {
  // /metrics prints airradar_wifi_rx_state{state} for EVERY state, 1 on the
  // current one, so a dashboard on {state="bound"} reads 0, not absent.
  CHECK_EQ((int)WRX_STATES, 6);
  int ones = 0;
  for (int i = 0; i < WRX_STATES; i++) {
    CHECK(wifiRxVerdictName((WifiRxVerdict)i) != nullptr);
    ones += wifiRxStateValue(WRX_CSI, (WifiRxVerdict)i);
  }
  CHECK_EQ(ones, 1);
  CHECK_EQ(wifiRxStateValue(WRX_CSI, WRX_CSI), 1);
  CHECK_EQ(wifiRxStateValue(WRX_CSI, WRX_HOLDS), 0);
  CHECK_EQ(wifiRxStateValue((WifiRxVerdict)99, WRX_UNREAD), 1);   // out of range is unread
}

// ------------------------------------- a re-init zeroes the driver's counters
TEST(wifi_rxpool_stats_do_not_count_a_reinit_s_counter_reset_as_refusals) {
  // Code review I3: esf_buf_setup() memsets g_lmac_cnt on any (re-)init, so
  // the 16-bit difference across it reads as up to 65,535 refusals. A new
  // limit (from a known one) is that re-init: re-zero against it instead.
  WifiRxStats s;
  wifiRxStatsInit(&s, 100, 7);
  wifiRxStatsNote(&s, 3, 24, 130, 7);
  CHECK_EQ(s.fullTotal, 30u);
  wifiRxStatsNote(&s, 0, 32, 0, 0);               // the core re-initialised: 32, zeroed
  CHECK_EQ(s.fullTotal, 30u);
  CHECK_EQ(s.noMemTotal, 0u);
  wifiRxStatsNote(&s, 0, 32, 5, 1);               // and counts on from its own zero
  CHECK_EQ(s.fullTotal, 35u);
  CHECK_EQ(s.noMemTotal, 1u);
}
