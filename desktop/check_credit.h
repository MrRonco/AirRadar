// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_credit.h — `--screen credit`, see check_credit.cpp.
#pragma once
#include <stdint.h>
// fb: the harness's copy of the panel, which redraw() repaints in full.
// Prints one line per expectation; false if any failed.
bool checkCredit(const uint16_t* fb, void (*redraw)());
