// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fscache.h — the one place the FATFS cache partition is mounted (C13).
//
// Logos, the route table and the map cache all live on the same "ffat"
// partition and each used to mount it with FFat.begin(true), which formats
// on any mount failure. They now all call fsCacheMount(): the first call
// decides (logic/fs_plan.h) and every later call returns the same answer.
// Loop context (boot).
#pragma once

// True if the cache filesystem is usable. On false the caller runs without
// its persistent tier; nothing is formatted unless the partition was erased.
bool fsCacheMount();
