/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Franco Raso
 * Linked into the fixture only for the "two hooks" case: a second, local
 * onAllocFailed, as two C++ translation units with a static each would give. */
#define IRAM __attribute__((section(".iram1.fixture"), noinline, used))
extern volatile unsigned sink;
IRAM static void onAllocFailed(unsigned a, unsigned b, const char* c) { sink = a + b + (unsigned)c; }
void (*keep_dup_hook)(unsigned, unsigned, const char*) = onAllocFailed;
