// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_busy.h — whether each optional network task is alive, for the heap
// trap (rule 44). Volatile reads of each task's in-progress flag: safe from
// any task, no lock. Kept apart from logos.h and maptiles.h so a reader
// does not pull in LVGL (and its header warnings) just to ask.
#pragma once

bool enrichWxBusy();    // net/enrich.cpp: the weather task
bool enrichIssBusy();   // net/enrich.cpp: the ISS task
bool logosFetching();   // net/logos.cpp: a logo task
bool mapFetchBusy();    // net/maptiles.cpp: the mapfetch task
