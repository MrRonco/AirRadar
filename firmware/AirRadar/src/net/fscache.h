// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fscache.h — the one place the FATFS cache partition is mounted (C13).
//
// Logos, the route table and the map cache all used to live on the "ffat"
// partition, and each mounted it with FFat.begin(true), which formats on any
// mount failure. Since v7.3.0 the map cache is the only user (rule 22: logos
// and routes are RAM only; tools/policy-check.sh fatfs-owner holds it). It
// calls fsCacheMount(): the first call decides (logic/fs_plan.h) and every
// later call returns the same answer. Loop context (boot).
#pragma once
#include <stdint.h>
#include "../logic/flash_gate.h"

// True if the cache filesystem is usable. On false the caller runs without
// its persistent tier; nothing is formatted unless the partition was erased.
bool fsCacheMount();

// For /metrics (R2-C7, WP-A wires them): airradar_fs_ok and the reason.
// "unmountable" means data is on the partition, the mount failed and -- by
// design (C13) -- nothing was formatted: the map is fetched on every boot
// until the owner erases the partition. "undecided" means nothing mounted it
// (mapBegin() could not allocate its buffers). Loop context, after boot.
bool        fsCacheOk();
const char* fsCacheState();   // ok, formatted, no_partition, unmountable,
                              // format_failed, undecided

// Flash-operation gate (logic/flash_gate, R2-C8). Every FATFS write notes
// itself. Loop context only -- the map cache, the one writer, already is.
void fsFlashNote(uint32_t nowMs);
// The map's chunked write's next step against the gate (R3-C6): wait for a
// quiet bus before the open, never between its own chunks.
FlashWriteStep fsFlashWriteStep(bool opened, uint32_t nowMs);
