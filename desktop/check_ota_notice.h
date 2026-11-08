// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// check_ota_notice.h — `--check otanotice`, see check_ota_notice.cpp.
#pragma once
#include "harness.h"
// Prints one line per expectation; false if any failed. Leaves the notice
// hidden and the screen repainted.
bool checkOtaNotice(const HarnessFb& h);
