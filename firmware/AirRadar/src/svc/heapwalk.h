// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heapwalk.h — two-snapshot internal-heap diff for the leak hunt. Loop context.
// Compiled only when AR_DIAG is defined (config.h): it dumps raw heap bytes.
#pragma once
#include <Arduino.h>
#include "../config.h"
#ifdef AR_DIAG

bool   heapWalkSnapshotA();   // baseline
bool   heapWalkSnapshotB();   // after the window
String heapWalkDiff();        // blocks in B and not A, with their contents
#endif  // AR_DIAG
