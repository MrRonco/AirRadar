// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heaptrap_print.cpp — the heap trap's loop() half (rule 44): the only
// printer, the new-minimum watch, and the bench self-test.
//
// NEVER BLOCK loop() (review round 1, H1 / sec-M2). The trap exists to watch
// a fault; a console that stalls loop() for every line it prints would make
// the fault worse and fake the "shake" signature in /api/stalls. So:
//   * every line asks logic/heap_trap_ctx's print gate first: at most
//     AR_HEAPTRAP_PRINT_PER_PASS lines a pass and _PER_SEC a second;
//   * a line goes out only when the console can take it whole without
//     blocking (Serial.availableForWrite(), or no host connected, where the
//     USB CDC write discards instead of waiting); otherwise it waits for a
//     later pass, and after _STALE_MS it is dropped and counted;
//   * the sampler's records (captures, episode ends, low TLS sessions) wait
//     in logic/heap_trap_q's rings and are printed oldest first, one record
//     at a time, a line or two per pass from a cursor; each slot is handed
//     back only once its record's last line is out;
//   * failure records leave the ring only as they are printed, so a burst
//     fills the ring and the rest are counted, not printed;
//   * never Serial.printf(), which mallocs for any line over 64 bytes.
// Residual: availableForWrite() takes the CDC driver's TX lock with its
// 100 ms timeout, so it can wait while ANOTHER task is already blocked in a
// Serial write -- a stall that task's own print caused, not this one.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "heaptrap.h"
#include "heaptrap_priv.h"
#include "../config.h"
#include "../core/state.h"

static HeapPrintGate s_gate;
static HeapHoReader s_rd;                         // the record being printed, and its line
static uint8_t s_baseline = 0;                    // 0 not yet, 1 taken and waiting, 2 printed
static HeapBaseline s_base;
static char s_baseHolder[AR_HEAPTRAP_NAME_LEN];
static uint32_t s_ringLostSeen = 0;
static HeapMinLog s_minLog;
static HeapMinCap s_minCap;
static HeapUnseen s_unseen;
static bool s_minPending = false;                 // a "[heap] new min" waiting for the gate
static HeapMinLine s_minLine;
static char s_minHolder[AR_HEAPTRAP_NAME_LEN];
static uint32_t s_webMin0 = 0;
static uint32_t s_webDropMin = UINT32_MAX;        // the minimum a web call last set
static int8_t s_webDropRoute = HT_ROUTE_NONE;

uint32_t heapTrapPrintDropped() { return s_gate.dropped; }
uint32_t heapTrapUnseenLows() { return s_unseen.count; }

// What the console takes without blocking: -1 when no host is listening
// (the CDC write then discards rather than waits). The gate calls it at most
// once a pass, and only for a line its budgets would let out (R2-L1).
static int32_t consoleRoom(void*, uint32_t* doneMs) {
  if (!Serial) return -1;
  const int a = Serial.availableForWrite();
  *doneMs = millis();                             // after any wait on the CDC lock
  return a < 0 ? 0 : (int32_t)a;
}

// One line through the gate. True when it is done with (written or dropped);
// false when it must wait for a later pass.
static bool emit(uint32_t nowMs, const char* line, size_t n) {
  if (!n) return true;
  switch (heapPrintAsk(&s_gate, nowMs, n, consoleRoom, nullptr)) {
    case HPV_WRITE: Serial.write((const uint8_t*)line, n); return true;
    case HPV_DROP:  return true;
    default:        return false;
  }
}

void heapTrapPrintBegin(bool snapshotBuffers) {
  heapPrintGateInit(&s_gate, AR_HEAPTRAP_PRINT_PER_PASS, AR_HEAPTRAP_PRINT_PER_SEC,
                    AR_HEAPTRAP_PRINT_STALE_MS, AR_HEAPTRAP_PRINT_BACKOFF_MS);
  heapMinLogInit(&s_minLog, AR_HEAPTRAP_LOG_MIN_BYTES);
  heapMinCapInit(&s_minCap, AR_HEAPTRAP_MIN_CAPTURE_STEP);
  heapHoReaderInit(&s_rd);
  char line[256];
  // setup(), before anything else prints: a plain write is fine here.
  const size_t n = heapTrapFormatArmed(line, sizeof line, snapshotBuffers);
  Serial.write((const uint8_t*)line, n);
}

void heapTrapWebEnter() {
  g_ht.route = HT_ROUTE_NONE;
  s_webMin0 = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
}

void heapTrapWebExit() {
  const uint32_t m = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  if (m < s_webMin0) {
    s_webDropMin = m;
    s_webDropRoute = g_ht.route;
  }
  g_ht.route = HT_ROUTE_NONE;
}

static void printRing(uint32_t nowMs, char* line, size_t cap) {
  for (;;) {
    HeapFailRec r;
    portENTER_CRITICAL(&g_ht.ringMux);
    const bool got = heapFailPeek(&g_ht.ring, &r);
    portEXIT_CRITICAL(&g_ht.ringMux);
    if (!got || !emit(nowMs, line, heapTrapFormatFail(line, cap, &r))) break;
    portENTER_CRITICAL(&g_ht.ringMux);
    heapFailDrop(&g_ht.ring);                     // a slot frees only once it is printed
    portEXIT_CRITICAL(&g_ht.ringMux);
  }
  const uint32_t lost = g_ht.ring.overflow;
  if (lost != s_ringLostSeen &&
      emit(nowMs, line, heapTrapFormatLost(line, cap, lost - s_ringLostSeen)))
    s_ringLostSeen = lost;
}

// Line `i` of the record in `slot` of ring `kind`; 0 past its last line.
static size_t formatRecord(uint8_t kind, unsigned slot, unsigned i, char* line, size_t cap,
                           uint32_t minNow) {
  switch (kind) {
    case HOK_SNAP:
      return g_ht.snaps ? heapTrapFormatSnapLine(line, cap, &g_ht.snaps[slot], i) : 0;
    case HOK_END:
      return heapTrapFormatEndLine(line, cap, &g_ht.end[slot],
                                   g_ht.ctx ? &g_ht.ctx->endHist[slot] : nullptr, minNow, i);
    case HOK_SESS:
      return (g_ht.ctx && i == 0) ? heapTrapFormatTlsSession(line, cap, &g_ht.ctx->sessOut[slot])
                                  : 0;
    default:
      return 0;
  }
}

// The sampler's records, in the order it made them: an episode's captures,
// then its end, then the next episode's (logic/heap_trap_q).
static void printRecords(uint32_t nowMs, char* line, size_t cap) {
  bool minRead = false;
  uint32_t mn = 0;
  for (;;) {
    unsigned slot = 0;
    const uint8_t kind = heapHoReadNext(&g_ht.ho, &s_rd, &slot);
    if (kind == HOK_NONE) return;
    if (kind == HOK_END && !minRead) {
      mn = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
      minRead = true;
    }
    const size_t n = formatRecord(kind, slot, s_rd.line, line, cap, mn);
    if (!n) {                                     // all of it is out: hand the slot back
      heapHoReadDone(&g_ht.ho, &s_rd);
      continue;
    }
    if (!emit(nowMs, line, n)) return;
    heapHoReadAdvance(&s_rd);
  }
}

// A new low of the allocator's minimum. Its values are taken now; the line
// may go out a pass or two later (a still lower one replaces it).
static void watchNewMin() {
  // Every pass, so an episode long ago cannot hide a short dip now.
  const bool seen = heapDipSeenPass(&s_unseen, g_ht.dip.episodes, g_ht.dip.below);
  const uint32_t mn = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  if (!heapMinLogStep(&s_minLog, mn)) return;
  HeapMinLine m{};
  m.minNow = mn;
  m.freeNow = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  // A heap walk: only for a line not already waiting (review round 2, R2-L2).
  if (!s_minPending) {
    m.largestNow = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    m.largestRead = true;
  }
  m.busy = heapTrapBusyNow();
  uint32_t grantMs = 0;
  if (tlsHolderName(s_minHolder, sizeof s_minHolder, &grantMs)) {
    m.tlsHolder = s_minHolder;
    m.tlsAgeMs = millis() - grantMs;
  }
  // The minimum is monotonic, so equal to what a web call left means that
  // call is where it fell (or a core-0 task did it while the call ran).
  m.webPath = (mn == s_webDropMin) ? heapTrapRoutePath(s_webDropRoute) : nullptr;
  m.samplerLow = g_ht.dip.lowestEver;
  m.unseen = heapMinUnseen(&s_unseen, mn, AR_HEAPTRAP_DIP_BYTES, seen);
  // One capture, so a dip too short for the sampler (or a near-dip above its
  // threshold) still gets a task list; a dip it saw has its own capture.
  if (g_ht.snaps && !htLoadAcq(&g_ht.minCapWanted) &&
      heapMinCaptureWanted(&s_minCap, mn, seen, heapHoSpare(&g_ht.ho) > 0)) {
    g_ht.minSerial++;
    m.captured = true;
    m.serial = g_ht.minSerial;
    htStoreRel(&g_ht.minCapWanted, true);
  }
  heapMinLineMerge(&s_minLine, s_minPending, &m);   // keeps a promised "min #K"
  s_minPending = true;
}

#if AR_HEAPTRAP_SELFTEST
// HIL 32 (a) and (c). Blocking on purpose, and printing straight to Serial:
// it is a bench image. loop() spawns nothing while it runs, and it starts
// only once no network task holds RAM, so the failed allocation it expects
// is its own.
static void* s_stBlocks[AR_HEAPTRAP_SELFTEST_MAX_BLOCKS];

static void selfTestWrite(char* line) { Serial.write((const uint8_t*)line, strlen(line)); }

// Internal RAM in CHUNK blocks, after the `n` already held, until free is
// below `target`; how many it holds then.
static size_t selfTestFill(uint32_t target = AR_HEAPTRAP_SELFTEST_TARGET, size_t n = 0) {
  while (n < AR_HEAPTRAP_SELFTEST_MAX_BLOCKS &&
         heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= target) {
    void* p = heap_caps_malloc(AR_HEAPTRAP_SELFTEST_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) break;
    s_stBlocks[n++] = p;
  }
  return n;
}

static void selfTestFree(size_t n) {
  for (size_t i = 0; i < n; ++i) heap_caps_free(s_stBlocks[i]);
}

static void selfTestRun(char* line, size_t cap) {
  const uint32_t before = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  snprintf(line, cap, AR_HEAPTRAP_SELFTEST_TAG ": start, free %lu, target below %lu\n",
           (unsigned long)before, (unsigned long)AR_HEAPTRAP_SELFTEST_TARGET);
  selfTestWrite(line);
  Serial.flush();
  const size_t n = selfTestFill();
  const uint32_t held = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  void* big = heap_caps_malloc(AR_HEAPTRAP_SELFTEST_FAIL_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const bool bigFailed = (big == nullptr);
  if (big) heap_caps_free(big);
  delay(AR_HEAPTRAP_SELFTEST_HOLD_MS);            // the sampler sees the dip
  selfTestFree(n);
  const uint32_t after = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  snprintf(line, cap,
           AR_HEAPTRAP_SELFTEST_TAG ": held %u blocks of %u B, free %lu during the hold; "
           "the %lu B request %s; all freed, free %lu\n",
           (unsigned)n, (unsigned)AR_HEAPTRAP_SELFTEST_CHUNK, (unsigned long)held,
           (unsigned long)AR_HEAPTRAP_SELFTEST_FAIL_BYTES, bigFailed ? "failed as expected"
                                                                     : "SUCCEEDED (unexpected)",
           (unsigned long)after);
  selfTestWrite(line);
  const uint32_t pn = g_ht.pollN;
  snprintf(line, cap,
           AR_HEAPTRAP_SELFTEST_TAG ": done; sampler %lu polls since boot, poll avg %lu us, "
           "max %lu us\n",
           (unsigned long)pn, (unsigned long)(pn ? g_ht.pollSumUs / pn : 0),
           (unsigned long)g_ht.pollMaxUs);
  selfTestWrite(line);
}

// The sampler's own state, read across cores (it is the only writer).
static uint32_t stEpisodes() { return __atomic_load_n(&g_ht.dip.episodes, __ATOMIC_ACQUIRE); }
static bool stBelow() { return __atomic_load_n(&g_ht.dip.below, __ATOMIC_ACQUIRE); }
static uint8_t stSnaps() { return __atomic_load_n(&g_ht.dip.snaps, __ATOMIC_ACQUIRE); }

// Wait, at most BURST_WAIT_MS, while `still()` holds.
template <typename F> static void selfTestWaitWhile(F still) {
  const uint32_t t0 = millis();
  while (still() && millis() - t0 < AR_HEAPTRAP_SELFTEST_BURST_WAIT_MS) delay(1);
}

// HIL 32 (c): a burst of episodes back to back, closer together than loop()
// can print them -- it prints nothing until the burst is over. `pattern`
// has one letter per dip: 's' shallow (the fill stops at most a CHUNK under
// TARGET, too shallow for a deeper capture), 'D' deep (after the edge
// capture it fills on to DEEPER_BYTES under it, earning one deeper
// capture). Each dip is held until the sampler has opened its episode and
// taken its capture (and a deep one its deeper capture), or for
// BURST_WAIT_MS when no slot can be had, and released until it has closed
// it, so each is exactly one episode however long a capture takes.
static uint32_t stSnapFree() { return __atomic_load_n(&g_ht.dip.snapFree, __ATOMIC_ACQUIRE); }
static uint32_t stSkipped() { return __atomic_load_n(&g_ht.ho.deeperSkipped, __ATOMIC_ACQUIRE); }

static void selfTestDip(uint32_t episode, bool deep) {
  size_t n = selfTestFill();
  selfTestWaitWhile([&] { return stEpisodes() < episode || (stBelow() && stSnaps() == 0); });
  if (deep && stBelow() && stSnaps() > 0) {
    const uint32_t edge = stSnapFree();
    if (edge > AR_HEAPTRAP_DEEPER_BYTES) {
      n = selfTestFill(edge - AR_HEAPTRAP_DEEPER_BYTES, n);
      selfTestWaitWhile([] { return stSnaps() < 2; });   // its deeper capture, or a skip
    }
  }
  selfTestFree(n);
  selfTestWaitWhile([] { return stBelow(); });
}

static void selfTestBurst(char* line, size_t cap, const char* pattern) {
  const uint32_t ep0 = stEpisodes(), ov0 = heapTrapOverflow(), sk0 = stSkipped();
  const uint32_t q0 = __atomic_load_n(&g_ht.ho.q[HOK_SNAP].head, __ATOMIC_ACQUIRE);
  const unsigned dips = (unsigned)strlen(pattern);
  snprintf(line, cap, AR_HEAPTRAP_SELFTEST_TAG ": burst %s (%u dips): start\n", pattern, dips);
  selfTestWrite(line);
  Serial.flush();
  const uint32_t t0 = millis();
  for (unsigned i = 0; i < dips; ++i) selfTestDip(ep0 + i + 1, pattern[i] == 'D');
  const uint32_t took = millis() - t0;
  const uint32_t q1 = __atomic_load_n(&g_ht.ho.q[HOK_SNAP].head, __ATOMIC_ACQUIRE);
  snprintf(line, cap,
           AR_HEAPTRAP_SELFTEST_TAG ": burst %s: done in %lu ms; episodes %lu, "
           "captures queued %lu, overflow +%lu, deeper skipped +%lu\n",
           pattern, (unsigned long)took, (unsigned long)(stEpisodes() - ep0),
           (unsigned long)(q1 - q0), (unsigned long)(heapTrapOverflow() - ov0),
           (unsigned long)(stSkipped() - sk0));
  selfTestWrite(line);
}

// Everything the trap had to say is out. (s_minPending is loop()'s own;
// the failure ring's head is written by the alloc-failed hook, from any
// task, so it is read atomically -- review round 1, L-3.)
static bool selfTestQuiet() {
  return heapHoIdle(&g_ht.ho) &&
         __atomic_load_n(&g_ht.ring.head, __ATOMIC_ACQUIRE) == g_ht.ring.tail && !s_minPending;
}

// The bursts of HIL 32 (c), in order: four shallow dips (the guarantee);
// a deep one and three shallow (review round 1, M-1: with one slot held for
// the next edge, the fourth lost its capture); seven shallow, a deep one
// and one more (the capacity: the eighth's deeper capture is skipped and
// counted apart, the ninth loses its capture and, the end ring holding
// eight, its end record).
static const char* const kBursts[] = {"ssss", "Dsss", "sssssssDs"};
constexpr uint8_t kBurstN = sizeof kBursts / sizeof kBursts[0];

// (a) once; then, each once the console has caught up and BURST_GAP_MS
// later, every burst; and after each, once it has all printed, the totals.
static void selfTestLoop(uint32_t nowMs, char* line, size_t cap) {
  static uint8_t phase = 0;            // 0 (a), 1..kBurstN a burst, kBurstN+1 last totals, +2 done
  static uint32_t quietAt = 0;         // 0: the console has not caught up since the last step
  static uint32_t idleWaitFrom = 0;
  if (phase > kBurstN + 1) return;
  if (phase == 0) {
    if (nowMs < AR_HEAPTRAP_SELFTEST_AT_MS) return;
    const bool idle = heapTrapBusyNow() == 0 && tlsHolderTask() == nullptr;
    if (!idle && nowMs < AR_HEAPTRAP_SELFTEST_AT_MS + AR_HEAPTRAP_SELFTEST_WAIT_MS) return;
    selfTestRun(line, cap);
    phase = 1;
    return;
  }
  if (!quietAt) {
    if (!selfTestQuiet()) return;
    quietAt = nowMs ? nowMs : 1;
    idleWaitFrom = 0;
    if (phase >= 2) {
      snprintf(line, cap,
               AR_HEAPTRAP_SELFTEST_TAG ": burst %s printed; dips_total %lu, "
               "overflow_total %lu (ring %lu, slots %lu, print drops %lu), deeper_skipped %lu\n",
               kBursts[phase - 2], (unsigned long)stEpisodes(),
               (unsigned long)heapTrapOverflow(), (unsigned long)g_ht.ring.overflow,
               (unsigned long)g_ht.ho.overflow, (unsigned long)heapTrapPrintDropped(),
               (unsigned long)stSkipped());
      selfTestWrite(line);
    }
    if (phase == kBurstN + 1) phase++;
    return;
  }
  if (nowMs - quietAt < AR_HEAPTRAP_SELFTEST_BURST_GAP_MS) return;
  const bool idle = heapTrapBusyNow() == 0 && tlsHolderTask() == nullptr;
  if (!idleWaitFrom) idleWaitFrom = nowMs;
  if (!idle && nowMs - idleWaitFrom < AR_HEAPTRAP_SELFTEST_WAIT_MS) return;
  selfTestBurst(line, cap, kBursts[phase - 1]);
  phase++;
  quietAt = 0;
}
#endif  // AR_HEAPTRAP_SELFTEST

// The steady heap a dip's block counts are compared with (HIL 32 b). Taken
// once; printed through the gate like everything else.
// Taken at the first idle moment (no network task, no TLS holder) after
// AR_HEAPTRAP_BASELINE_AT_MS, so it is not a handshake's low, or at the
// give-up time regardless; either way the line says what was running (R4-L2).
static void printBaseline(uint32_t nowMs, char* line, size_t cap) {
  if (s_baseline == 0) {
    if (nowMs < AR_HEAPTRAP_BASELINE_AT_MS) return;   // nothing read before then
    const uint16_t busy = heapTrapBusyNow();
    uint32_t grantMs = 0;
    const bool held = tlsHolderName(s_baseHolder, sizeof s_baseHolder, &grantMs);
    const HeapBaselineDue due = heapBaselineDue(nowMs, AR_HEAPTRAP_BASELINE_AT_MS,
                                                AR_HEAPTRAP_BASELINE_GIVEUP_MS, busy, held);
    if (due == HBD_NOT_YET) return;
    multi_heap_info_t info;                       // the one heap walk, taken once
    heap_caps_get_info(&info, MALLOC_CAP_INTERNAL);
    s_base = HeapBaseline{};
    s_base.ms = nowMs;
    s_base.freeInt = (uint32_t)info.total_free_bytes;
    s_base.largest = (uint32_t)info.largest_free_block;
    s_base.allocBlocks = (uint32_t)info.allocated_blocks;
    s_base.allocBytes = (uint32_t)info.total_allocated_bytes;
    s_base.freeBlocks = (uint32_t)info.free_blocks;
    s_base.busy = busy;
    s_base.tlsHolder = held ? s_baseHolder : nullptr;
    s_base.tlsAgeMs = held ? millis() - grantMs : 0;
    s_base.notIdle = (due == HBD_GAVE_UP);
    s_baseline = 1;
  }
  if (s_baseline == 1 && emit(nowMs, line, heapTrapFormatBaseline(line, cap, &s_base)))
    s_baseline = 2;
}

void heapTrapLoop(uint32_t nowMs) {
  char line[256];
  heapPrintPassBegin(&s_gate, nowMs);
  watchNewMin();
  // In order of what names a cause soonest: the failures, then the dip.
  printRing(nowMs, line, sizeof line);
  printRecords(nowMs, line, sizeof line);
  if (s_minPending && emit(nowMs, line, heapTrapFormatNewMin(line, sizeof line, &s_minLine)))
    s_minPending = false;
  printBaseline(nowMs, line, sizeof line);
#if AR_HEAPTRAP_SELFTEST
  selfTestLoop(nowMs, line, sizeof line);
#endif
}
