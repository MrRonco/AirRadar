// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// checks.h — ./airradar-ui --check NAME (checks.cpp).
#pragma once
bool runCheck(const char* name);
// Walk an erased panel to a first-run step (wifi, wifipass, location,
// password, feeder) through the real handlers; false if it was not reached.
bool runFirstRunTo(const char* step);
