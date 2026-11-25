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

// The driver as the bound leaves it: 16 dynamic, CSI off.
Img bound() {
  Img m;
  memset(&m, 0, sizeof m);
  put32(m.mc, AR_WIFI_MC_STATIC_RX, 4);
  put32(m.mc, AR_WIFI_MC_DYN_RX, 16);
  put32(m.mc, AR_WIFI_MC_DYN_TX, 32);
  put32(m.mc, AR_WIFI_MC_CSI, 0);
  put32(m.mc, AR_WIFI_MC_AMPDU_RX, 1);
  put32(m.mc, AR_WIFI_MC_BA_WIN, 8);
  put32(m.txrx, AR_WIFI_TXRX_RXLEN, AR_WIFI_RXLEN_NO_CSI);
  m.eb[kDesc + AR_WIFI_EB_TYPE] = AR_WIFI_EB_RXDYN_TYPE;
  put16(m.eb, kDesc + AR_WIFI_EB_INUSE, 2);
  put16(m.eb, kDesc + AR_WIFI_EB_LIMIT, 16);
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
  CHECK_EQ(p.dynamicRx, 16);
  CHECK_EQ(p.csi, 0);
}

TEST(wifi_rxpool_plan_with_static_buffers_leaves_the_core_fields_alone) {
  // useStaticBuffers(true): the core skips its six; so does the plan. The
  // bound applies either way.
  const WifiRxPlan p = wifiRxPlan(true);
  CHECK(!p.setBuffers);
  CHECK_EQ(p.dynamicRx, 16);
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
  CHECK_EQ(rb.dynRxCfg, 16u);
  CHECK_EQ(rb.dynTx, 32u);
  CHECK_EQ(rb.csi, 0u);
  CHECK_EQ(rb.ampduRx, 1u);
  CHECK_EQ(rb.baWin, 8u);
  CHECK_EQ(rb.rxBufLen, (uint32_t)AR_WIFI_RXLEN_NO_CSI);
  CHECK_EQ((int)rb.descType, AR_WIFI_EB_RXDYN_TYPE);
  CHECK_EQ((int)rb.inUse, 2);
  CHECK_EQ((int)rb.limit, 16);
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
  // The config copy took 16 but the pool's own limit did not: exactly what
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

TEST(wifi_rxpool_verdict_names_match_the_readme) {
  // airradar_wifi_rx_bound{state=...}: the README lists these spellings.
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
           std::string("[wifi] rx pool 16 csi 0 len 1600 (static 4, tx 32, ampdu rx 1 win 8): "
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
