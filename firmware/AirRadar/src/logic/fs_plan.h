// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fs_plan.h — when the cache partition may be formatted (security review C13).
//
// All three cache owners called FFat.begin(true), i.e. format_if_mount_failed.
// In IDF 5.5.4 (vfs_fat_spiflash.c) that formats on FR_NO_FILESYSTEM or
// FR_INT_ERR -- results that a virgin partition, a damaged boot sector and a
// transient fault during mount can all produce -- so one bad mount could wipe
// every logo, route and map cache. What the core can NOT tell apart, from
// the mount result alone, is "never had a filesystem" from "has a damaged
// one". The raw partition can: a partition that was never written is erased
// flash, 0xFF throughout. So the decision is made from the raw bytes, read
// BEFORE mounting (wear levelling writes its own state sectors during the
// first mount attempt, after which the partition is no longer blank):
//   blank      -> mount with format (first boot after an erase: as before)
//   not blank  -> mount WITHOUT format; on failure, run without caches
//                 this boot and say so. The data is left alone for the owner
//                 to recover or erase deliberately.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum FsPlan : uint8_t {
  FS_PLAN_NONE,     // no FAT partition: run without caches
  FS_PLAN_FORMAT,   // erased partition: format it (first boot)
  FS_PLAN_MOUNT,    // something is there: mount, never format
};

bool   fsBytesErased(const uint8_t* buf, size_t n);   // all 0xFF (and n > 0)
FsPlan fsMountPlan(bool partitionFound, bool headBlank, bool tailBlank);
