// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_reap.h — when loop() may delete a finished network task (rule 45).
//
// A task whose stack is in PSRAM is created with
// xTaskCreatePinnedToCoreWithCaps() and must be deleted with
// vTaskDeleteWithCaps(), from another task: self-deletion would have IDF
// spawn a helper task to free the memory. So a network task no longer calls
// vTaskDelete(NULL). It finishes its scoped work (rule 17's destructors
// run), clears its busy flag, sets its park flag, and suspends itself for
// good (net/net_tasks.cpp netTaskPark). loop() then asks this module, once a
// pass per kind, what to do with it.
//
// The proof that a reaped task is not running, on any core:
//   - the device passes `suspended` = eTaskGetState() == eSuspended. In the
//     shipped libfreertos.a (arduino-esp32 3.3.10) eTaskGetState() takes the
//     kernel lock and FIRST compares the handle with BOTH cores' current task,
//     returning eRunning if either matches; eSuspended additionally means the
//     task is on the suspended list and waits on no event and no
//     notification;
//   - nothing ever resumes a parked task (no code holds its handle but the
//     reaper), so once it is suspended it stays suspended: the observation
//     cannot go stale between this decision and the delete;
//   - `parked` (the task's own flag, written immediately before its
//     vTaskSuspend(NULL)) is required as well, so a task that some library
//     suspended mid-work is never taken for a finished one.
// A task that is not both parked and suspended is never reaped. One that
// stays that way for AR_NET_TASK_STUCK_MS after its spawn is reported, once,
// and its kind stays occupied, as an unfinished task's busy flag did before.
//
// The slot of a kind is occupied from the spawn until the reap, so "one task
// of each kind at a time" (CLAUDE.md "Threading contract") now holds for a
// parked task as well, and net_cap counts parked tasks as alive.
#pragma once
#include <stdint.h>
#include "../config.h"
#include "net_kind.h"

struct NetSlot {
  bool     used;            // spawned and not yet reaped
  bool     internalStack;   // the PSRAM stack could not be had
  bool     stuckReported;
  uint32_t spawnMs;
};

struct NetReap {
  NetSlot  slot[NK_COUNT];
  uint32_t reapedTotal;     // tasks deleted after their park
  uint32_t stuckTotal;      // tasks reported as never parking, once each
  uint32_t internalTotal;   // tasks created with an internal stack (fallback)
};

enum NetReapAct : uint8_t {
  NRA_NONE,                 // nothing to do for this kind this pass
  NRA_REAP,                 // delete it now (the slot is already free)
  NRA_STUCK,                // report it once; it is NOT deleted
};

void netReapInit(NetReap& r);
// No task of kind k exists, running or parked.
bool netReapKindFree(const NetReap& r, NetKind k);
// Bit k set while a task of kind k exists (spawned and not yet reaped).
uint8_t netReapAliveMask(const NetReap& r);
// A task of kind k was created at nowMs. internalStack: its PSRAM stack
// failed and it runs on an internal one (counted). Ignored for an occupied
// kind, which the caller never spawns (netReapKindFree).
void netReapStarted(NetReap& r, NetKind k, bool internalStack, uint32_t nowMs);
// One pass's decision for kind k. parked: the task's park flag. suspended:
// eTaskGetState() == eSuspended. NRA_REAP frees the slot and counts the reap.
NetReapAct netReapStep(NetReap& r, NetKind k, bool parked, bool suspended, uint32_t nowMs);
