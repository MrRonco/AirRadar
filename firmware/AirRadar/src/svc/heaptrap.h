// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heaptrap.h — the internal-heap trap (rule 44, HIL 32). Release code.
//
// Three probes, because no single one can name what held ~151 KB of internal
// RAM in RC7's 744 B reading:
//   * a failed-allocation hook (heap_caps_register_failed_alloc_callback),
//     which queues fixed records for loop() to print;
//   * a sampler task that polls free internal RAM every AR_HEAPTRAP_PERIOD_MS
//     and, below AR_HEAPTRAP_DIP_BYTES, snapshots the task list, the app's
//     in-flight flags, the TLS holder, loop's stage and the web route;
//   * loop()'s "[heap] new min" line for a dip too short for the sampler.
// The decisions and the text are logic/heap_trap (host-tested); this file is
// the part that needs the chip.
#pragma once
#include <stdint.h>

// First thing in setup(): registers the hook, allocates the snapshot buffers
// in PSRAM and starts the sampler. Prints the "[heap] trap armed" line.
void heapTrapBegin();
// Every loop pass: prints queued records, a finished snapshot, an episode's
// end, a low TLS session and a new minimum -- a line or two at a time, never
// blocking (heaptrap_print.cpp). With AR_HEAPTRAP_SELFTEST it also runs the
// bench self-test once.
void heapTrapLoop(uint32_t nowMs);
// loop() marks the stage it is in (core/stall.h StallStage, or HT_STAGE_NONE).
void heapTrapStage(uint8_t stage);
// svc/web.cpp: around server.handleClient(), and the route a handler serves.
void heapTrapWebEnter();
void heapTrapWebRoute(int route);
void heapTrapWebExit();

// /metrics (rule 18: each is written at one site in logic/heap_trap).
uint32_t heapTrapDips();                 // airradar_heap_dips_total
uint32_t heapTrapDipLow();               // airradar_heap_dip_low_bytes
uint32_t heapTrapAllocFailed();          // airradar_alloc_failed_total
uint32_t heapTrapAllocFailedLastSize();  // airradar_alloc_failed_last_size
uint32_t heapTrapOverflow();             // airradar_heaptrap_overflow_total
uint32_t heapTrapDeeperSkipped();        // airradar_heaptrap_deeper_skipped_total
// Review round 1, H2.5 and H2.6.
uint32_t heapTrapSamplerMin();           // airradar_heap_sampler_min_bytes
uint32_t heapTrapUnseenLows();           // airradar_heap_unseen_lows_total
uint32_t heapTrapTlsSessionLow();        // airradar_tls_session_low_bytes
uint32_t heapTrapTlsLowSessions();       // airradar_tls_low_sessions_total
