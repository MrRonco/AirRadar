// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_reap.h — when loop() may delete a finished network task (rule 45).
//
// A network task is created with xTaskCreatePinnedToCoreWithCaps() (its
// stack in internal RAM since RC10; RC9's PSRAM stacks were reverted, rule
// 45) and must be deleted with vTaskDeleteWithCaps(), from another task:
// self-deletion would have IDF spawn a helper task to free the memory. So
// a network task no longer calls vTaskDelete(NULL). It finishes its scoped
// work (rule 17's destructors run), clears its busy flag, sets its park
// flag, and suspends itself for good (net/net_tasks.cpp netTaskPark).
// loop() then asks this module, once a pass per kind, what to do with it.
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
// stays that way for its kind's threshold (netReapStuckMs) after its spawn is
// reported, once, and its kind stays occupied, as an unfinished task's busy
// flag did before. A reported task is then RELIEVED (review round 1,
// security M3): it stops counting against AR_NET_OPTIONAL_MAX, so the other
// optional kinds run again beside it. At most AR_NET_STUCK_RELIEF_MAX are
// relieved at once (the lowest kinds), so the memory worst case is bounded:
// see config.h. It is still never deleted until it parks.
//
// Two limits of relief, both accepted for RC9 (security review round 2,
// R2-3). (1) Relief frees a cap slot, not the TLS slot: a stuck TLS task
// still holds tlsTryAcquire()'s single session, so only the plain-HTTP ISS
// task gets anything done beside it; releasing the slot from outside would
// hand a second task the gate while the stuck one may still be inside its
// session, which is the concurrent-TLS starvation the slot exists to prevent.
// With the header and handshake bounds a TLS task is stuck only if a bound
// is missed. (2) With two stuck kinds, only the lowest is relieved, so when a
// lower kind sticks after a higher one, relief moves to it and the higher
// one counts against the cap again. Relieving both would add a second
// 13,168 B task (stack and TCB, internal) to the proven worst case; both are
// on the gauge either way.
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
  bool     stuckReported;
  uint32_t spawnMs;
};

struct NetReap {
  NetSlot  slot[NK_COUNT];
  uint32_t reapedTotal;     // tasks deleted after their park
  uint32_t stuckTotal;      // tasks reported as never parking, once each
  uint32_t startedTotal;    // tasks created: startedTotal = reapedTotal + alive
  uint32_t createFailedTotal;  // creates refused for want of internal RAM (review L-4)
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
// A task of kind k was created at nowMs (counted in startedTotal). Ignored,
// and counted nowhere, for an occupied kind, which the caller never spawns
// (netReapKindFree).
void netReapStarted(NetReap& r, NetKind k, uint32_t nowMs);
// netSpawn() asked FreeRTOS for a task of kind k and got none (no internal
// block for the stack or the TCB). Counted once per refused create; the kind
// stays free and nothing is started (security review round 1, L-4).
void netReapCreateFailed(NetReap& r, NetKind k);
// How many tasks exist now (spawned and not yet reaped): the
// airradar_net_tasks_alive gauge, so startedTotal - reapedTotal can be
// checked against it exactly (code review round 1, L2).
uint32_t netReapAliveCount(const NetReap& r);
// One pass's decision for kind k. parked: the task's park flag. suspended:
// eTaskGetState() == eSuspended. NRA_REAP frees the slot and counts the reap.
// A spawn stamped after nowMs is not stuck (its age is negative, not huge).
NetReapAct netReapStep(NetReap& r, NetKind k, bool parked, bool suspended, uint32_t nowMs);
// How long a task of kind k may run before it is reported stuck.
uint32_t netReapStuckMs(NetKind k);
// Bit k set while a task of kind k exists and has been reported stuck
// (the airradar_net_tasks_stuck gauge counts these).
uint8_t netReapStuckMask(const NetReap& r);
// The stuck optional tasks that no longer count against the cap: at most
// AR_NET_STUCK_RELIEF_MAX of netReapStuckMask(), lowest kinds first.
uint8_t netReapReliefMask(const NetReap& r);
// May a task of kind k be created now? Its kind is free and, for an
// optional kind, fewer than AR_NET_OPTIONAL_MAX optional tasks count
// (relieved ones excluded). netSpawn()'s own check, behind the callers'
// netSpawnAllowed() (code review round 1, M4).
bool netReapMaySpawn(const NetReap& r, NetKind k);
