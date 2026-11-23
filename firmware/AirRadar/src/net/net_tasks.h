// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_tasks.h — creating, parking and reaping the network tasks (rule 45).
//
// Every network task (feeder, route, wx, iss, logo, mapfetch) is created by
// netSpawn() with its stack in PSRAM, falling back to an internal stack,
// counted, when PSRAM cannot supply one. A PSRAM-stack task must never run
// code that disables the cache: no FATFS, NVS, esp_partition, OTA or
// spi_flash call, directly or through anything it calls (rule 45;
// tests/release/test_net_task_flash.sh checks the release ELF).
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
// deferred it. The feeder is never deferred by the cap.
bool netSpawnAllowed(NetKind k, uint32_t nowMs);
// Create the task of kind k with `arg`. false: no task (not even with an
// internal stack, or the kind is occupied); the caller clears its busy flag.
bool netSpawn(NetKind k, void* arg, uint32_t nowMs);
// The task's last act: never returns.
[[noreturn]] void netTaskPark(NetKind k);
// Reap parked tasks; report one that has not parked in AR_NET_TASK_STUCK_MS.
void netReapLoop(uint32_t nowMs);

uint8_t  netTasksAliveMask();        // bit k: a task of kind k exists
uint32_t netStackInternalTotal();    // airradar_net_stack_internal_total
uint32_t netSpawnDeferredTotal();    // airradar_net_spawn_deferred_total
uint32_t netTaskStuckTotal();        // airradar_net_task_stuck_total
uint32_t netTasksReapedTotal();      // airradar_net_tasks_reaped_total
