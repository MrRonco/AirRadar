// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heaptrap.cpp — the internal-heap trap's device half (rule 44). See heaptrap.h.
//
// WHERE EACH PIECE MAY RUN, AND WHAT IT MAY TOUCH (the rule 44 contract):
//
//   onAllocFailed()  runs inside heap_caps_* in the FAILING task -- the Wi-Fi
//     task, lwIP, mbedTLS, a task spawn -- or in an ISR, possibly while the
//     flash cache is disabled. It is IRAM_ATTR and calls only IRAM or ROM
//     code: xPortInIsrContext, pcTaskGetName, esp_timer_get_time, the port's
//     critical section, spi_flash_cache_enabled (all IRAM in the shipped
//     3.3.10 link map) and logic/heap_trap's heapFailPush (HEAP_TRAP_IRAM).
//     heap_caps_get_free_size and _largest_free_block are FLASH code, so
//     they are read only from a task with the cache on; an ISR record says
//     so instead. It touches only s_ring (internal .bss), never allocates,
//     prints, takes an LVGL lock or builds a String, and holds s_ringMux
//     (the _SAFE macros, so an ISR may take it) only for the copy.
//   samplerTask()    is an ordinary task. No ordinary task runs while the
//     cache is off: a flash operation suspends the scheduler on its own core
//     and parks the other one in an IRAM loop (esp_ipc). So the sampler MAY
//     read and write PSRAM, and its snapshot buffers live there; it never
//     touches flash itself. Its 1 ms poll reads only internal RAM.
//   heapTrapLoop()   is loop() (core 1): the only printer. It prints with
//     Serial.write() of a stack buffer, never Serial.printf(), which mallocs
//     for any line over 64 bytes -- the wrong moment to allocate.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <esp_memory_utils.h>
#include <esp_private/cache_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
// lwip_socket_dbg_get_socket() is declared after the header's own extern "C"
// block closes, so without this C++ looks for a mangled name lwIP never defines.
extern "C" {
#include <lwip/priv/sockets_priv.h>
}
#include "heaptrap.h"
#include "../config.h"
#include "../core/state.h"
#include "../core/stall.h"
#include "../net/net_busy.h"
#include "../logic/heap_trap.h"

static_assert(HT_BUSY_FEEDER == BUSY_FEEDER && HT_BUSY_ROUTE == BUSY_ROUTE &&
              HT_BUSY_WX == BUSY_WX && HT_BUSY_ISS == BUSY_ISS &&
              HT_BUSY_LOGO == BUSY_LOGO && HT_BUSY_MAP == BUSY_MAP,
              "logic/heap_trap's busy bits are core/stall.h's");
static_assert(ST_WEB == 1 && ST_N == 10, "heapTrapStageName() lists core/stall.h's stages");
static_assert(AR_HEAPTRAP_NAME_LEN == configMAX_TASK_NAME_LEN,
              "a snapshot name holds exactly a FreeRTOS task name");

// ---------------------------------------------------------------- the hook
static HeapFailRing s_ring;                       // internal .bss: the hook's only data
static portMUX_TYPE s_ringMux = portMUX_INITIALIZER_UNLOCKED;

static void IRAM_ATTR onAllocFailed(size_t size, uint32_t caps, const char* fn) {
  const bool isr = xPortInIsrContext();
  const uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
  uint32_t freeInt = 0, largestInt = 0;
  // Flash functions: only from a task, and only with the cache on (a task
  // never runs with it off, but the check is one IRAM load).
  if (!isr && spi_flash_cache_enabled()) {
    freeInt = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    largestInt = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  }
  const char* task = isr ? nullptr : pcTaskGetName(NULL);
  const char* func = (fn && esp_ptr_in_drom(fn)) ? fn : nullptr;   // a flash literal, or nothing
  portENTER_CRITICAL_SAFE(&s_ringMux);
  heapFailPush(&s_ring, ms, (uint32_t)size, caps, freeInt, largestInt, func, task, isr);
  portEXIT_CRITICAL_SAFE(&s_ringMux);
}

// ------------------------------------------------------------- the sampler
static HeapDip s_dip;                             // written by the sampler only
static HeapSnap* s_snap = nullptr;                // PSRAM
static TaskStatus_t* s_status = nullptr;          // PSRAM scratch for uxTaskGetSystemState
static bool s_snapReady = false;                  // sampler sets (release), loop clears
static bool s_endReady = false;
static uint32_t s_endEpisode, s_endDurMs, s_endSamples, s_endLow;
static uint32_t s_slotOverflow = 0;               // written in heapTrapSlotOffer only
static volatile uint8_t s_stage = HT_STAGE_NONE;  // loop writes, sampler reads
static volatile int8_t s_route = HT_ROUTE_NONE;

#ifdef AR_HEAPTRAP_SELFTEST
// The sampler's own cost, measured on the bench only (HIL 32 a).
static uint32_t s_pollN = 0, s_pollSumUs = 0, s_pollMaxUs = 0;
#endif

static bool loadAcq(const bool* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void storeRel(bool* p, bool v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

static uint16_t busyNow() {
  return (g_fetchInProgress ? HT_BUSY_FEEDER : 0) | (g_routeFetching ? HT_BUSY_ROUTE : 0) |
         (enrichWxBusy() ? HT_BUSY_WX : 0) | (enrichIssBusy() ? HT_BUSY_ISS : 0) |
         (logosFetching() ? HT_BUSY_LOGO : 0) | (mapFetchBusy() ? HT_BUSY_MAP : 0);
}

// lwIP sockets in use. lwip_socket_dbg_get_socket() is straight-line address
// arithmetic over lwIP's static socket table (read from the shipped
// liblwip.a: fd - 48, 16 slots of 20 bytes, no lock, no call), and a slot
// is in use while its first word, conn, is set. One aligned read per slot,
// nothing changed: not a raw lwIP call in rule 42's sense.
static int8_t socketsInUse() {
  int n = 0;
  for (int fd = LWIP_SOCKET_OFFSET; fd < LWIP_SOCKET_OFFSET + CONFIG_LWIP_MAX_SOCKETS; ++fd) {
    struct lwip_sock* s = lwip_socket_dbg_get_socket(fd);
    if (s && *(struct netconn* volatile*)&s->conn) ++n;
  }
  return (int8_t)n;
}

static void capture(HeapSnap* s, uint32_t freeNow, uint32_t nowMs) {
  s->episode = s_dip.episodes;
  s->index = (uint8_t)(s_dip.snaps + 1);
  s->ms = nowMs;
  s->freeInt = freeNow;
  s->largestInt = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  s->minInt = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  s->freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  s->busy = busyNow();
  s->tlsYield = tlsYieldRequested() ? 1 : 0;
  s->tlsConn = g_tlsConnCount;
  s->loopStage = s_stage;
  s->webRoute = s_route;
  s->sockets = socketsInUse();
  s->socketsMax = CONFIG_LWIP_MAX_SOCKETS;
  void* holder = tlsHolderTask();
  s->tlsHolder = holder ? HT_TLS_GONE : HT_TLS_FREE;
  // The walk runs inside the kernel's critical section (every task's stack
  // is scanned for its high-water mark) -- once per capture, never per poll.
  // A name pointer is valid only until its task is deleted, so it is copied
  // straight away, bounded; the worst a just-deleted task can leave is a
  // garbled name, never a fault (the TCB was internal RAM).
  const UBaseType_t got = uxTaskGetSystemState(s_status, AR_HEAPTRAP_MAX_TASKS, nullptr);
  s->taskShown = (uint16_t)got;
  s->taskCount = (uint16_t)(got ? got : uxTaskGetNumberOfTasks());
  for (UBaseType_t i = 0; i < got; ++i) {
    const TaskStatus_t& t = s_status[i];
    HeapTaskRec& r = s->tasks[i];
    heapTrapCopyName(r.name, sizeof r.name, t.pcTaskName);
    r.state = (uint8_t)t.eCurrentState;
    r.prio = (uint8_t)t.uxCurrentPriority;
    r.core = (t.xCoreID == tskNO_AFFINITY) ? (int8_t)-1 : (int8_t)t.xCoreID;
    r.hwm = (uint32_t)t.usStackHighWaterMark;     // bytes: StackType_t is uint8_t here
    r.extStack = esp_ptr_external_ram(t.pxStackBase) ? 1 : 0;
    if (holder && t.xHandle == holder) s->tlsHolder = (int8_t)i;
  }
}

static void onEvent(HeapDipEvent ev, uint32_t freeNow, uint32_t nowMs) {
  if (ev == HDE_RECOVER) {
    // An episode that ended with no snapshot at all lost it (loop never
    // freed the slot in time). Counted once, through the slot rule.
    heapTrapSlotOffer(s_dip.snaps > 0 || !s_snap, true, &s_slotOverflow);
    if (heapTrapSlotOffer(!loadAcq(&s_endReady), true, &s_slotOverflow)) {
      s_endEpisode = s_dip.episodes;
      s_endDurMs = s_dip.lastDurMs;
      s_endSamples = s_dip.lastSamples;
      s_endLow = s_dip.lastLow;
      storeRel(&s_endReady, true);                // ready flag last
    }
    return;
  }
  if (!s_snap) return;                            // no PSRAM: counted, not captured
  // ENTER and DEEPER both wait for a free slot; ENTER's capture is retried
  // as DEEPER until it lands, and only an episode that never got one is lost.
  if (heapTrapSlotOffer(!loadAcq(&s_snapReady), false, &s_slotOverflow)) {
    capture(s_snap, freeNow, nowMs);
    heapDipSnapTaken(&s_dip, freeNow);
    storeRel(&s_snapReady, true);                 // ready flag last
  }
}

static void samplerTask(void*) {
  const TickType_t period = pdMS_TO_TICKS(AR_HEAPTRAP_PERIOD_MS) ? pdMS_TO_TICKS(AR_HEAPTRAP_PERIOD_MS) : 1;
  for (;;) {
#ifdef AR_HEAPTRAP_SELFTEST
    const int64_t t0 = esp_timer_get_time();
#endif
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    const uint32_t freeNow = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const HeapDipEvent ev = heapDipStep(&s_dip, freeNow, now);
#ifdef AR_HEAPTRAP_SELFTEST
    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    s_pollN++;
    s_pollSumUs += us;
    if (us > s_pollMaxUs) s_pollMaxUs = us;
#endif
    if (ev != HDE_NONE) onEvent(ev, freeNow, now);
    vTaskDelay(period);
  }
}

// ------------------------------------------------------------- loop side
static HeapMinLog s_minLog;
static uint32_t s_ringLostSeen = 0;
static uint32_t s_webMin0 = 0;
static uint32_t s_webDropMin = UINT32_MAX;        // the minimum a web call last set
static int8_t s_webDropRoute = HT_ROUTE_NONE;

static void emit(const char* line, size_t n) {
  if (n) Serial.write((const uint8_t*)line, n);   // never printf: it mallocs past 64 B
}

void heapTrapStage(uint8_t stage) { s_stage = stage; }

void heapTrapWebEnter() {
  s_route = HT_ROUTE_NONE;
  s_webMin0 = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
}

void heapTrapWebRoute(int route) { s_route = (int8_t)route; }

void heapTrapWebExit() {
  const uint32_t m = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  if (m < s_webMin0) {
    s_webDropMin = m;
    s_webDropRoute = s_route;
  }
  s_route = HT_ROUTE_NONE;
}

void heapTrapBegin() {
  heapFailRingInit(&s_ring);
  heapDipInit(&s_dip, AR_HEAPTRAP_DIP_BYTES, AR_HEAPTRAP_HYST_BYTES, AR_HEAPTRAP_DEEPER_BYTES,
              AR_HEAPTRAP_SNAPS_PER_DIP);
  heapMinLogInit(&s_minLog, AR_HEAPTRAP_LOG_MIN_BYTES);
  heap_caps_register_failed_alloc_callback(onAllocFailed);
  s_snap = (HeapSnap*)heap_caps_calloc(1, sizeof(HeapSnap), MALLOC_CAP_SPIRAM);
  s_status = (TaskStatus_t*)heap_caps_calloc(AR_HEAPTRAP_MAX_TASKS, sizeof(TaskStatus_t),
                                             MALLOC_CAP_SPIRAM);
  if (!s_snap || !s_status) {
    heap_caps_free(s_snap);
    heap_caps_free(s_status);
    s_snap = nullptr;
    s_status = nullptr;
  }
  char line[256];
  emit(line, heapTrapFormatArmed(line, sizeof line, s_snap != nullptr));
  if (xTaskCreatePinnedToCore(samplerTask, "heaptrap", AR_HEAPTRAP_STACK, nullptr,
                              AR_HEAPTRAP_PRIO, nullptr, AR_HEAPTRAP_CORE) != pdPASS)
    Serial.println("[heap] trap: sampler not started - only failed allocations are trapped");
}

static void drainRing(char* line, size_t cap) {
  HeapFailRec r;
  for (;;) {
    portENTER_CRITICAL(&s_ringMux);
    const bool got = heapFailPop(&s_ring, &r);
    portEXIT_CRITICAL(&s_ringMux);
    if (!got) break;
    emit(line, heapTrapFormatFail(line, cap, &r));
  }
  const uint32_t lost = s_ring.overflow;
  if (lost != s_ringLostSeen) {
    emit(line, heapTrapFormatLost(line, cap, lost - s_ringLostSeen));
    s_ringLostSeen = lost;
  }
}

static void printNewMin(char* line, size_t cap) {
  const uint32_t mn = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  if (!heapMinLogStep(&s_minLog, mn)) return;
  char holder[AR_HEAPTRAP_NAME_LEN];
  const bool held = tlsHolderName(holder, sizeof holder);
  // The minimum is monotonic, so equal to what a web call left means that
  // call is where it fell (or a core-0 task did it while the call ran).
  const char* web = (mn == s_webDropMin) ? heapTrapRoutePath(s_webDropRoute) : nullptr;
  emit(line, heapTrapFormatNewMin(line, cap, mn,
                                  (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                                  (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                                  busyNow(), held ? holder : nullptr, web));
}

#ifdef AR_HEAPTRAP_SELFTEST
// HIL 32 (a). Blocking on purpose: loop() spawns nothing while it runs, and it
// starts only once no network task holds RAM, so the one failed allocation
// it expects is its own.
static void selfTestRun(char* line, size_t cap) {
  static void* blocks[AR_HEAPTRAP_SELFTEST_MAX_BLOCKS];
  const uint32_t before = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  snprintf(line, cap, AR_HEAPTRAP_SELFTEST_TAG ": start, free %lu, target below %lu\n",
           (unsigned long)before, (unsigned long)AR_HEAPTRAP_SELFTEST_TARGET);
  emit(line, strlen(line));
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
  emit(line, strlen(line));
  const uint32_t pn = s_pollN;
  snprintf(line, cap,
           AR_HEAPTRAP_SELFTEST_TAG ": done; sampler %lu polls since boot, poll avg %lu us, "
           "max %lu us\n",
           (unsigned long)pn, (unsigned long)(pn ? s_pollSumUs / pn : 0),
           (unsigned long)s_pollMaxUs);
  emit(line, strlen(line));
}

static void selfTestLoop(uint32_t nowMs, char* line, size_t cap) {
  static bool done = false;
  if (done || nowMs < AR_HEAPTRAP_SELFTEST_AT_MS) return;
  const bool idle = busyNow() == 0 && tlsHolderTask() == nullptr;
  if (!idle && nowMs < AR_HEAPTRAP_SELFTEST_AT_MS + AR_HEAPTRAP_SELFTEST_WAIT_MS) return;
  done = true;
  selfTestRun(line, cap);
}
#endif  // AR_HEAPTRAP_SELFTEST

void heapTrapLoop(uint32_t nowMs) {
  (void)nowMs;
  char line[256];
  drainRing(line, sizeof line);
  if (s_snap && loadAcq(&s_snapReady)) {
    for (unsigned i = 0;; ++i) {
      const size_t n = heapTrapFormatSnapLine(line, sizeof line, s_snap, i);
      if (!n) break;
      emit(line, n);
    }
    storeRel(&s_snapReady, false);                // the sampler may write it again
  }
  if (loadAcq(&s_endReady)) {
    emit(line, heapTrapFormatRecover(line, sizeof line, s_endEpisode, s_endDurMs, s_endSamples,
                                     s_endLow,
                                     (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    storeRel(&s_endReady, false);
  }
  printNewMin(line, sizeof line);
#ifdef AR_HEAPTRAP_SELFTEST
  selfTestLoop(nowMs, line, sizeof line);
#endif
}

uint32_t heapTrapDips() { return s_dip.episodes; }
uint32_t heapTrapDipLow() { return s_dip.lastLow; }
uint32_t heapTrapAllocFailed() { return s_ring.total; }
uint32_t heapTrapAllocFailedLastSize() { return s_ring.lastSize; }
uint32_t heapTrapOverflow() { return s_ring.overflow + s_slotOverflow; }
