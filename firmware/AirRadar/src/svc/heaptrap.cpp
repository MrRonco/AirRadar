// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heaptrap.cpp — the internal-heap trap's hook and sampler (rule 44). See
// heaptrap.h; loop()'s printing is heaptrap_print.cpp.
//
// WHERE EACH PIECE MAY RUN, AND WHAT IT MAY TOUCH (the rule 44 contract):
//
//   onAllocFailed()  runs inside heap_caps_* in the FAILING task -- the Wi-Fi
//     task, lwIP, mbedTLS, a task spawn -- or in an ISR, possibly while the
//     flash cache is disabled. It is IRAM_ATTR and calls only IRAM or ROM
//     code (tests/release/heaptrap-iram.sh proves it on the linked ELF).
//     It reads ONE heap value, heap_caps_get_free_size (O(1), no lock, but
//     flash code), and only from a task with the cache on and a ring with
//     room: never the largest block, whose block walk under the heap lock
//     would run once per failure inside the failing task (review sec-M1).
//     It touches only g_ht.ring (internal .bss), never allocates, prints,
//     takes an LVGL lock or builds a String, and holds g_ht.ringMux (the
//     _SAFE macros, so an ISR may take it) only for the copy.
//   samplerTask()    is an ordinary task. No ordinary task runs while the
//     cache is off: a flash operation suspends the scheduler on its own core
//     and parks the other one in an IRAM loop (esp_ipc). So the sampler MAY
//     read and write PSRAM, and its buffers live there. It is also blind for
//     the length of every flash operation (rule 22: 150-220 ms a write); a
//     dip inside one is caught by the allocator's minimum and by the hook.
//   heaptrap_print.cpp is loop() (core 1): the only printer.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <esp_memory_utils.h>
#include <esp_debug_helpers.h>
#include <esp_private/cache_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
// lwip_socket_dbg_get_socket() is declared after the header's own extern "C"
// block closes, so without this C++ looks for a mangled name lwIP never defines.
extern "C" {
#include <lwip/priv/sockets_priv.h>
}
#include "heaptrap.h"
#include "heaptrap_priv.h"
#include "../net/wifi_rxbound.h"   // rule 46: the RX pool's statistics, sampled here
#include "../config.h"
#include "../core/state.h"
#include "../core/stall.h"
#include "../net/net_busy.h"

static_assert(HT_BUSY_FEEDER == BUSY_FEEDER && HT_BUSY_ROUTE == BUSY_ROUTE &&
              HT_BUSY_WX == BUSY_WX && HT_BUSY_ISS == BUSY_ISS &&
              HT_BUSY_LOGO == BUSY_LOGO && HT_BUSY_MAP == BUSY_MAP,
              "logic/heap_trap's busy bits are core/stall.h's");
static_assert(ST_WEB == 1 && ST_N == 10, "heapTrapStageName() lists core/stall.h's stages");
static_assert(AR_HEAPTRAP_NAME_LEN == configMAX_TASK_NAME_LEN,
              "a snapshot name holds exactly a FreeRTOS task name");

HeapTrapShared g_ht;

// ---------------------------------------------------------------- the hook
// Frames above the hook: heap_caps_alloc_failed (skipped), then the heap
// function, then its callers -- the allocation site is in the first few.
static constexpr unsigned kSkipFrames = 1;

static void IRAM_ATTR onAllocFailed(size_t size, uint32_t caps, const char* fn) {
  const bool isr = xPortInIsrContext();
  const uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
  uint32_t freeInt = 0;
  uint32_t pcs[AR_HEAPTRAP_PCS];
  unsigned npcs = 0;
  // Everything after this runs on the FAILING task's stack, so its room is
  // measured first (review rounds 2 and 3, R2-L4 and R3-L1): under the read
  // margin nothing is read at all (heap_caps_get_free_size is a call with
  // frames of its own), under the unwind margin the free value but no
  // callers. Both inputs are IRAM-safe: the stack pointer register, and the
  // TCB's stack start (pxTaskGetStackStart, IRAM in this core). An ISR runs
  // on the interrupt stack, which that start does not describe: it reads
  // nothing anyway.
  uint8_t how = isr ? (uint8_t)HFH_ISR
                    : heapTrapHowForStack((uint32_t)esp_cpu_get_sp(),
                                          (uint32_t)pxTaskGetStackStart(NULL),
                                          AR_HEAPTRAP_READ_STACK_MARGIN, AR_HEAPTRAP_BT_STACK_MARGIN);
  if (how == HFH_STACK_LOW || how == HFH_ISR) {
    // nothing more to do on this stack
  } else if (!spi_flash_cache_enabled()) {
    how = HFH_CACHE_OFF;                                         // sec-L2: say so, never 0
  } else if (heapFailRingFull(&g_ht.ring)) {
    how = HFH_BUSY;                                              // a burst: count, cost nothing
  } else {
    freeInt = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  }
  if (how == HFH_READ) {
    // The callers, from this task's own stack (internal, or PSRAM with the
    // cache on): esp_backtrace_* are IRAM and check each frame before
    // reading the next.
    esp_backtrace_frame_t f;
    esp_backtrace_get_start(&f.pc, &f.sp, &f.next_pc);
    for (unsigned depth = 0; depth < kSkipFrames + AR_HEAPTRAP_PCS && f.next_pc; ++depth) {
      if (depth >= kSkipFrames) pcs[npcs++] = f.next_pc;
      if (!esp_backtrace_get_next_frame(&f)) break;
    }
  }
  const char* task = isr ? nullptr : pcTaskGetName(NULL);
  const char* func = (fn && esp_ptr_in_drom(fn)) ? fn : nullptr;   // a flash literal, or nothing
  portENTER_CRITICAL_SAFE(&g_ht.ringMux);
  heapFailPush(&g_ht.ring, ms, (uint32_t)size, caps, freeInt, how, func, task, pcs, npcs);
  portEXIT_CRITICAL_SAFE(&g_ht.ringMux);
}

// ------------------------------------------------------------- the sampler
static TaskStatus_t* s_status = nullptr;          // PSRAM scratch for uxTaskGetSystemState

uint16_t heapTrapBusyNow() {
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

// The task walk runs inside the kernel's critical section (every task's
// stack is scanned for its high-water mark), so it is timed and taken only
// for an episode's first capture and for a new-minimum capture (review M2).
// A name pointer is valid only until its task is deleted, so it is copied
// straight away, bounded; the worst a just-deleted task can leave is a
// garbled name, never a fault (the TCB was internal RAM).
static void walkTasks(HeapSnap* s, void* holder) {
  const int64_t t0 = esp_timer_get_time();
  const UBaseType_t got = uxTaskGetSystemState(s_status, AR_HEAPTRAP_MAX_TASKS, nullptr);
  s->walkUs = (uint32_t)(esp_timer_get_time() - t0);
  s->walked = 1;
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

// walk: the first capture of an episode, or a new-minimum capture. Only
// those take the two walks under a lock -- the task list (kernel lock) and
// heap_caps_get_info (heap lock, review round 2, R2-L3); a deeper capture
// reads the O(1) values and the sampler's own history and table.
static void capture(HeapSnap* s, uint8_t kind, uint32_t serial, uint8_t index, uint32_t freeNow,
                    uint32_t nowMs, bool walk) {
  const int64_t t0 = esp_timer_get_time();
  memset(s, 0, sizeof *s);
  s->kind = kind;
  s->episode = serial;
  s->index = index;
  s->ms = nowMs;
  s->freeInt = freeNow;
  if (walk) {
    multi_heap_info_t info;                       // one walk, under the heap lock
    heap_caps_get_info(&info, MALLOC_CAP_INTERNAL);
    s->infoRead = 1;
    s->largestInt = (uint32_t)info.largest_free_block;
    s->allocBlocks = (uint32_t)info.allocated_blocks;
    s->freeBlocks = (uint32_t)info.free_blocks;
    s->allocBytes = (uint32_t)info.total_allocated_bytes;
  }
  s->minInt = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  s->freePsram = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  s->samplerLow = g_ht.dip.lowestEver;
  s->busy = heapTrapBusyNow();
  s->tlsYield = tlsYieldRequested() ? 1 : 0;
  s->tlsConn = g_tlsConnCount;
  s->loopStage = g_ht.stage;
  s->webRoute = g_ht.route;
  s->sockets = socketsInUse();
  s->socketsMax = CONFIG_LWIP_MAX_SOCKETS;
  void* holder = tlsHolderTask();
  uint32_t grantMs = 0;
  if (holder && tlsHolderName(s->tlsName, sizeof s->tlsName, &grantMs)) {
    s->tlsHolder = HT_TLS_GONE;                   // until the walk finds it
    s->tlsAgeMs = nowMs - grantMs;
  } else {
    s->tlsHolder = HT_TLS_FREE;
  }
  heapHistView(&g_ht.ctx->hist, &s->hist);
  s->last = g_ht.ctx->ev.last;
  s->evN = (uint8_t)heapEvLogCopy(&g_ht.ctx->ev, s->ev, AR_HEAPTRAP_SNAP_EVENTS);
  if (walk) walkTasks(s, holder);
  else s->taskCount = (uint16_t)uxTaskGetNumberOfTasks();
  s->captureUs = (uint32_t)(esp_timer_get_time() - t0);
}

// One sample of everything the snapshot will want to look back on. Single
// writer: this task, which is also the only reader (capture()).
static void sampleContext(uint32_t freeNow, uint32_t nowMs) {
  HeapTrapCtx* c = g_ht.ctx;
  heapHistPush(&c->hist, freeNow, nowMs);
  void* holder = tlsHolderTask();
  char name[AR_HEAPTRAP_NAME_LEN];
  const char* nm = nullptr;
  if (holder != c->ev.lastHolder || holder != c->tls.holder) {    // only on a change
    tlsHolderName(name, sizeof name);
    nm = name;
  }
  heapEvLogStep(&c->ev, nowMs, heapTrapBusyNow(), holder, nm, g_ht.route);
  if (heapTlsWatchStep(&c->tls, holder, nm, freeNow, nowMs) == HTE_RELEASE &&
      c->tls.endLow < AR_HEAPTRAP_LOG_MIN_BYTES) {
    const int slot = heapHoReserve(&g_ht.ho, HOK_SESS, true);   // full: counted
    if (slot >= 0) {
      c->sessOut[slot] = c->tls;
      heapHoPublish(&g_ht.ho, HOK_SESS);          // published last
    }
  }
}

// The plan says which ring slots to write (logic/heap_trap_q: an edge may
// wait for a slot, a deeper capture takes only a slot beyond those held for
// the next edges, a lost capture or end record is counted, a skipped deeper
// one is counted apart); each is published after it is written.
static void onEvent(HeapDipEvent ev, uint32_t freeNow, uint32_t nowMs) {
  const HeapEvPlan p = heapTrapOnEvent(&g_ht.ho, ev, g_ht.snaps != nullptr, &g_ht.dip);
  if (p.capture) {
    const uint8_t index = (uint8_t)(g_ht.dip.snaps + 1);
    capture(&g_ht.snaps[p.snapSlot], HSK_DIP, g_ht.dip.episodes, index, freeNow, nowMs,
            index == 1);
    heapDipSnapTaken(&g_ht.dip, freeNow);
    heapHoPublish(&g_ht.ho, HOK_SNAP, index == 1);   // published last
  }
  if (p.endRecord) {
    g_ht.end[p.endSlot] = HeapEndRec{g_ht.dip.episodes, g_ht.dip.lastDurMs,
                                     g_ht.dip.lastSamples, g_ht.dip.lastLow, p.deeperMissed};
    if (g_ht.ctx)                                 // the bottom and the rise
      heapHistView(&g_ht.ctx->hist, &g_ht.ctx->endHist[p.endSlot]);
    heapHoPublish(&g_ht.ho, HOK_END);
  }
}

// loop() asked for one capture after a new allocator minimum (review M1).
// It asks only with buffers and a spare slot -- never one held for a dip's
// edge (heap_trap_q review round 1, L-2); a dip that took the spare
// meanwhile makes this a counted loss.
static void onMinCapture(uint32_t freeNow, uint32_t nowMs) {
  if (g_ht.snaps) {
    const int slot = heapHoReserveMin(&g_ht.ho);
    if (slot >= 0) {
      capture(&g_ht.snaps[slot], HSK_MIN, g_ht.minSerial, 1, freeNow, nowMs, true);
      heapHoPublish(&g_ht.ho, HOK_SNAP, false);
    }
  }
  htStoreRel(&g_ht.minCapWanted, false);
}

static void samplerTask(void*) {
  const TickType_t period = pdMS_TO_TICKS(AR_HEAPTRAP_PERIOD_MS) ? pdMS_TO_TICKS(AR_HEAPTRAP_PERIOD_MS) : 1;
  for (;;) {
#if AR_HEAPTRAP_SELFTEST
    const int64_t t0 = esp_timer_get_time();
#endif
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    const uint32_t freeNow = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const HeapDipEvent ev = heapDipStep(&g_ht.dip, freeNow, now);
    if (g_ht.ctx) sampleContext(freeNow, now);
#if AR_HEAPTRAP_SELFTEST
    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    g_ht.pollN++;
    g_ht.pollSumUs += us;
    if (us > g_ht.pollMaxUs) g_ht.pollMaxUs = us;
#endif
    if (ev != HDE_NONE) onEvent(ev, freeNow, now);
    if (htLoadAcq(&g_ht.minCapWanted)) onMinCapture(freeNow, now);
    // Rule 46: the Wi-Fi RX pool's peak, its ticks at the limit and its
    // refusals, at the same 1 ms (its bursts last 4-6 ms; loop() would miss
    // them). Four aligned loads of driver memory, after the trap's own work.
    wifiRxBoundSample();
    vTaskDelay(period);
  }
}

// ------------------------------------------------------------ boot, hooks
void heapTrapStage(uint8_t stage) { g_ht.stage = stage; }
void heapTrapWebRoute(int route) { g_ht.route = (int8_t)route; }

void heapTrapBegin() {
  portMUX_INITIALIZE(&g_ht.ringMux);
  heapFailRingInit(&g_ht.ring);
  heapDipInit(&g_ht.dip, AR_HEAPTRAP_DIP_BYTES, AR_HEAPTRAP_HYST_BYTES, AR_HEAPTRAP_DEEPER_BYTES,
              AR_HEAPTRAP_SNAPS_PER_DIP);
  heapHoInit(&g_ht.ho);
  g_ht.stage = HT_STAGE_NONE;
  g_ht.route = HT_ROUTE_NONE;
  heap_caps_register_failed_alloc_callback(onAllocFailed);
  g_ht.snaps = (HeapSnap*)heap_caps_calloc(AR_HEAPTRAP_SNAP_SLOTS, sizeof(HeapSnap),
                                           MALLOC_CAP_SPIRAM);
  g_ht.ctx = (HeapTrapCtx*)heap_caps_calloc(1, sizeof(HeapTrapCtx), MALLOC_CAP_SPIRAM);
  s_status = (TaskStatus_t*)heap_caps_calloc(AR_HEAPTRAP_MAX_TASKS, sizeof(TaskStatus_t),
                                             MALLOC_CAP_SPIRAM);
  if (!g_ht.snaps || !g_ht.ctx || !s_status) {
    heap_caps_free(g_ht.snaps);
    heap_caps_free(g_ht.ctx);
    heap_caps_free(s_status);
    g_ht.snaps = nullptr;
    g_ht.ctx = nullptr;
    s_status = nullptr;
  } else {
    heapHistInit(&g_ht.ctx->hist);
    heapEvLogInit(&g_ht.ctx->ev);
    heapTlsWatchInit(&g_ht.ctx->tls, AR_HEAPTRAP_LOG_MIN_BYTES);
  }
  heapTrapPrintBegin(g_ht.snaps != nullptr);
  if (xTaskCreatePinnedToCore(samplerTask, "heaptrap", AR_HEAPTRAP_STACK, nullptr,
                              AR_HEAPTRAP_PRIO, nullptr, AR_HEAPTRAP_CORE) != pdPASS)
    Serial.println("[heap] trap: sampler not started - only failed allocations are trapped");
}

// /metrics (rule 18: each value is written at one site in logic/heap_trap*).
uint32_t heapTrapDips() { return g_ht.dip.episodes; }
uint32_t heapTrapDipLow() { return g_ht.dip.lastLow; }
uint32_t heapTrapAllocFailed() { return g_ht.ring.total; }
uint32_t heapTrapAllocFailedLastSize() { return g_ht.ring.lastSize; }
uint32_t heapTrapOverflow() {
  return g_ht.ring.overflow + g_ht.ho.overflow + heapTrapPrintDropped();
}
uint32_t heapTrapDeeperSkipped() { return g_ht.ho.deeperSkipped; }
uint32_t heapTrapSamplerMin() {
  return g_ht.dip.lowestEver == UINT32_MAX ? 0 : g_ht.dip.lowestEver;
}
uint32_t heapTrapTlsSessionLow() { return g_ht.ctx ? g_ht.ctx->tls.lowestSession : 0; }
uint32_t heapTrapTlsLowSessions() { return g_ht.ctx ? g_ht.ctx->tls.lowSessions : 0; }
