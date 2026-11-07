// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_settings.h — `--check feeder` and `--check refuse` (check_settings.cpp).
#pragma once
// Each prints one line per expectation; false if any failed.
bool checkFeederRun();
bool checkRefuseRun();
bool checkTabsRun();     // --check tabs: the four settings tabs
bool checkBannerRun();   // --check banner: the no-password banner's copy
