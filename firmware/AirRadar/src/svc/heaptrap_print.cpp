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
//   * a snapshot is printed a line or two per pass from a cursor, and its
//     slot is handed back only once its last line is out;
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
static unsigned s_snapLine = 0;                   // the snapshot line printed next
static unsigned s_endLine = 0;                    // the end record's line printed next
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

static void printSnapshot(uint32_t nowMs, char* line, size_t cap) {
  if (!g_ht.snap || !htLoadAcq(&g_ht.snapReady)) return;
  for (;;) {
    const size_t n = heapTrapFormatSnapLine(line, cap, g_ht.snap, s_snapLine);
    if (!n) {                                     // all of it is out: hand the slot back
      s_snapLine = 0;
      htStoreRel(&g_ht.snapReady, false);
      return;
    }
    if (!emit(nowMs, line, n)) return;
    s_snapLine++;
  }
}

static void printEnd(uint32_t nowMs, char* line, size_t cap) {
  if (!htLoadAcq(&g_ht.endReady)) return;
  const HeapHistView* hist = g_ht.ctx ? &g_ht.ctx->endHist : nullptr;
  const uint32_t mn = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  for (;;) {
    const size_t n = heapTrapFormatEndLine(line, cap, &g_ht.end, hist, mn, s_endLine);
    if (!n) {
      s_endLine = 0;
      htStoreRel(&g_ht.endReady, false);
      return;
    }
    if (!emit(nowMs, line, n)) return;
    s_endLine++;
  }
}

static void printRecords(uint32_t nowMs, char* line, size_t cap) {
  printEnd(nowMs, line, cap);
  if (g_ht.ctx && htLoadAcq(&g_ht.sessReady) &&
      emit(nowMs, line, heapTrapFormatTlsSession(line, cap, &g_ht.ctx->sessOut)))
    htStoreRel(&g_ht.sessReady, false);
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
  if (g_ht.snap && !htLoadAcq(&g_ht.minCapWanted) &&
      heapMinCaptureWanted(&s_minCap, mn, seen, !htLoadAcq(&g_ht.snapReady))) {
    g_ht.minSerial++;
    m.captured = true;
    m.serial = g_ht.minSerial;
    htStoreRel(&g_ht.minCapWanted, true);
  }
  heapMinLineMerge(&s_minLine, s_minPending, &m);   // keeps a promised "min #K"
  s_minPending = true;
}

#if AR_HEAPTRAP_SELFTEST
// HIL 32 (a). Blocking on purpose, and printing straight to Serial: it is a
// bench image. loop() spawns nothing while it runs, and it starts only once
// no network task holds RAM, so the failed allocation it expects is its own.
static void selfTestWrite(char* line) { Serial.write((const uint8_t*)line, strlen(line)); }

static void selfTestRun(char* line, size_t cap) {
  static void* blocks[AR_HEAPTRAP_SELFTEST_MAX_BLOCKS];
  const uint32_t before = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  snprintf(line, cap, AR_HEAPTRAP_SELFTEST_TAG ": start, free %lu, target below %lu\n",
           (unsigned long)before, (unsigned long)AR_HEAPTRAP_SELFTEST_TARGET);
  selfTestWrite(line);
  Serial.flush();
  size_t n = 0;
  while (n < AR_HEAPTRAP_SELFTEST_MAX_BLOCKS &&
         heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= AR_HEAPTRAP_SELFTEST_TARGET) {
    void* p = heap_caps_malloc(AR_HEAPTRAP_SELFTEST_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) break;
    blocks[n++] = p;
  }
  const uint32_t held = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  void* big = heap_caps_malloc(AR_HEAPTRAP_SELFTEST_FAIL_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const bool bigFailed = (big == nullptr);
  if (big) heap_caps_free(big);
  delay(AR_HEAPTRAP_SELFTEST_HOLD_MS);            // the sampler sees the dip
  for (size_t i = 0; i < n; ++i) heap_caps_free(blocks[i]);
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

static void selfTestLoop(uint32_t nowMs, char* line, size_t cap) {
  static bool done = false;
  if (done || nowMs < AR_HEAPTRAP_SELFTEST_AT_MS) return;
  const bool idle = heapTrapBusyNow() == 0 && tlsHolderTask() == nullptr;
  if (!idle && nowMs < AR_HEAPTRAP_SELFTEST_AT_MS + AR_HEAPTRAP_SELFTEST_WAIT_MS) return;
  done = true;
  selfTestRun(line, cap);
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
  printSnapshot(nowMs, line, sizeof line);
  printRecords(nowMs, line, sizeof line);
  if (s_minPending && emit(nowMs, line, heapTrapFormatNewMin(line, sizeof line, &s_minLine)))
    s_minPending = false;
  printBaseline(nowMs, line, sizeof line);
#if AR_HEAPTRAP_SELFTEST
  selfTestLoop(nowMs, line, sizeof line);
#endif
}
