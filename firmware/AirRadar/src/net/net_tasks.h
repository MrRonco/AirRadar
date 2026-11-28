// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_tasks.h — creating, parking and reaping the network tasks (rule 45).
//
// Every network task (feeder, route, wx, iss, logo, mapfetch) is created by
// netSpawn() with its 12 KB stack in INTERNAL RAM (MALLOC_CAP_INTERNAL |
// MALLOC_CAP_8BIT), with no fallback to other memory. RC9's PSRAM stacks
// wiggled the screen and were reverted (rule 45). A task never touches
// flash: loop() owns NVS and the filesystem (threading contract, rule 22);
// tests/release/net-task-flash.sh checks both on the release ELF.
//
// Nothing else in net/ creates or deletes a task (tools/policy-check.sh
// forbids xTaskCreate* and vTaskDelete( there outside this file).
//
// A task never deletes itself. Its entry function finishes its scoped work
// (rule 17), clears its busy flag, and calls netTaskPark(), which never
// returns. loop() calls netReapLoop() once a pass, which deletes a parked,
// suspended task with vTaskDeleteWithCaps() (logic/net_reap has the proof).
//
// Spawning: in loop context, after the kind's own checks and beside
// tlsGateOpen() (rule 11), ask netSpawnAllowed(). false means deferred, not
// failed: mark nothing tried, ask again later. Then netSpawn().
//
// All of this is loop context only, except netTaskPark(), which only the
// task itself calls, as its last act.
#pragma once
#include <stdint.h>
#include "../logic/net_kind.h"

// The task entry points, one per kind, in NetKind order (ar_net_task_entries).
// extern "C" so the release-ELF check can find them by name.
extern "C" {
void feederTaskEntry(void* arg);     // net/feeder.cpp
void routeTaskEntry(void* arg);      // net/enrich.cpp
void wxTaskEntry(void* arg);         // net/enrich.cpp
void issTaskEntry(void* arg);        // net/enrich.cpp
void logoTaskEntry(void* arg);       // net/logos.cpp
void mapFetchTaskEntry(void* arg);   // net/maptiles.cpp
}

// May a task of kind k be created now? false: a task of the kind still exists
// (running, or parked and not yet reaped), or the two-task cap (logic/net_cap)
// deferred it. The feeder is never deferred by the cap. Reads millis()
// itself, so every ask in the want queue has one time base (code review
// round 1, M1).
bool netSpawnAllowed(NetKind k);
// Create the task of kind k with `arg`. false: no task (the kind is occupied,
// the cap is full -- logic/net_reap netReapMaySpawn, checked here as well as
// by netSpawnAllowed() -- or no internal stack could be had); the caller
// clears its busy flag.
bool netSpawn(NetKind k, void* arg);
// The task's last act: never returns.
[[noreturn]] void netTaskPark(NetKind k);
// Reap parked tasks; report one that has not parked within its kind's
// threshold (logic/net_reap netReapStuckMs), which then no longer holds the
// optional slot.
// Reads millis() itself, like netSpawn() and netSpawnAllowed(): loop()'s
// `now` is older than a spawn made in a tap handler (code review round 2, N1).
void netReapLoop();

uint32_t netTasksStuckNow();         // airradar_net_tasks_stuck (a gauge)
uint32_t netTasksStartedTotal();     // airradar_net_tasks_started_total
uint32_t netSpawnDeferredTotal();    // airradar_net_spawn_deferred_total
uint32_t netTaskStuckTotal();        // airradar_net_task_stuck_total
uint32_t netTasksReapedTotal();      // airradar_net_tasks_reaped_total
uint32_t netTasksAliveNow();         // airradar_net_tasks_alive (a gauge)
uint32_t netSpawnFailedTotal();      // airradar_net_spawn_failed_total
