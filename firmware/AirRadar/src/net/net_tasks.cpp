// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_tasks.cpp — see net_tasks.h. The policies are host-tested in
// logic/net_reap and logic/net_cap; this file only holds the handles and
// talks to FreeRTOS.
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#include <esp_heap_caps.h>
#include "net_tasks.h"
#include "../config.h"
#include "../core/stall.h"
#include "../logic/net_cap.h"
#include "../logic/net_reap.h"

// A mask of kinds and a mask of stall busy bits are the same number.
static_assert(BUSY_FEEDER == (1 << NK_FEEDER) && BUSY_ROUTE == (1 << NK_ROUTE) &&
              BUSY_WX == (1 << NK_WX) && BUSY_ISS == (1 << NK_ISS) &&
              BUSY_LOGO == (1 << NK_LOGO) && BUSY_MAP == (1 << NK_MAP),
              "NetKind order must be core/stall.h's busy-bit order");

// The only place a network task's entry is named for creation. The release
// ELF check reads this table to find the functions whose call graph must not
// reach flash (tests/release/net-task-flash.sh).
extern "C" const TaskFunction_t ar_net_task_entries[NK_COUNT] = {
  feederTaskEntry, routeTaskEntry, wxTaskEntry, issTaskEntry, logoTaskEntry, mapFetchTaskEntry,
};

static NetReap s_reap;
static NetCap s_cap;
static bool s_init = false;
static TaskHandle_t s_handle[NK_COUNT];
// Written by the task as its last act before vTaskSuspend(NULL); read by loop.
static volatile bool s_parked[NK_COUNT];

static void ensureInit() {
  if (s_init) return;
  netReapInit(s_reap);
  netCapInit(s_cap);
  s_init = true;
}

bool netSpawnAllowed(NetKind k) {
  ensureInit();
  return netCapAsk(s_cap, k, netReapAliveMask(s_reap), millis(), netReapReliefMask(s_reap)) ==
         NCAP_GRANT;
}

bool netSpawn(NetKind k, void* arg) {
  ensureInit();
  if (!netReapMaySpawn(s_reap, k)) return false;
  s_parked[k] = false;
  TaskHandle_t h = nullptr;
  // Internal RAM, always, and no second attempt with other caps (rule 45).
  // RC9 asked for PSRAM here: 12.8 K of internal heap saved a task, and the
  // whole screen wiggled on the cloud feed (HIL 33(b), blind A/B). Only
  // MALLOC_CAP_INTERNAL keeps heap_caps_malloc() off PSRAM; tested from the
  // source (tests/host/test_net_stack.cpp) and from the release ELF
  // (tests/release/net-task-flash.sh reads the caps word passed here).
  const BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(
      ar_net_task_entries[k], netKindName(k), AR_NET_TASK_STACK, arg, AR_NET_TASK_PRIO, &h,
      AR_NET_TASK_CORE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (ok != pdPASS || !h) {
    // No internal block for the stack or the TCB: the scarce thing again.
    // Counted so /metrics shows it, not only the console (review L-4).
    netReapCreateFailed(s_reap, k);
    return false;
  }
  s_handle[k] = h;
  netReapStarted(s_reap, k, millis());
  return true;
}

void netTaskPark(NetKind k) {
  if ((unsigned)k < (unsigned)NK_COUNT) s_parked[k] = true;
  // Suspended for good. Nothing resumes it (only the reaper holds the
  // handle); the loop is only there because the compiler cannot know that.
  for (;;) vTaskSuspend(NULL);
}

void netReapLoop() {
  ensureInit();
  const uint32_t nowMs = millis();   // the spawn stamps' time base (review round 2, N1)
  for (int i = 0; i < NK_COUNT; i++) {
    const NetKind k = (NetKind)i;
    if (netReapKindFree(s_reap, k)) continue;
    // The flag first, then the state: once the flag reads true the task has
    // finished its work, so a suspension seen AFTER that read can only be
    // its final vTaskSuspend(NULL), which nothing ever resumes. Read the
    // other way round, a suspension seen before the flag could in principle
    // belong to the task's working life.
    const bool parked = s_parked[k];
    const bool suspended = parked && s_handle[k] && eTaskGetState(s_handle[k]) == eSuspended;
    switch (netReapStep(s_reap, k, parked, suspended, nowMs)) {
      case NRA_REAP:
        vTaskDeleteWithCaps(s_handle[k]);   // frees the stack and the TCB now
        s_handle[k] = nullptr;
        s_parked[k] = false;
        break;
      case NRA_STUCK:
        Serial.printf("[net] %s task not finished after %lu s - not reaped, slot released\n",
                      netKindName(k), (unsigned long)(netReapStuckMs(k) / 1000UL));
        break;
      case NRA_NONE:
        break;
    }
  }
}

uint32_t netTasksStuckNow() {
  ensureInit();
  uint32_t n = 0;
  for (uint8_t m = netReapStuckMask(s_reap); m; m &= (uint8_t)(m - 1)) n++;
  return n;
}
uint32_t netTasksStartedTotal() { return s_reap.startedTotal; }
uint32_t netSpawnDeferredTotal() { return s_cap.deferredTotal; }
uint32_t netTaskStuckTotal() { return s_reap.stuckTotal; }
uint32_t netTasksReapedTotal() { return s_reap.reapedTotal; }
uint32_t netTasksAliveNow() { return netReapAliveCount(s_reap); }
uint32_t netSpawnFailedTotal() { return s_reap.createFailedTotal; }
