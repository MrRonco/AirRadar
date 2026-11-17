// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap_ctx.cpp — STUBS (round 2 RED): see heap_trap_ctx.h.
#include "heap_trap_ctx.h"
#include <string.h>

void heapPrintGateInit(HeapPrintGate* g, uint8_t, uint16_t, uint32_t) { memset(g, 0, sizeof *g); }
void heapPrintPassBegin(HeapPrintGate*, uint32_t) {}
HeapPrintVerdict heapPrintAsk(HeapPrintGate*, uint32_t, size_t, int32_t) { return HPV_WRITE; }
HeapEvPlan heapTrapOnEvent(uint8_t, bool, bool, bool, uint8_t, uint32_t*) { return HeapEvPlan{false, false}; }
void heapHistInit(HeapHist* h) { memset(h, 0, sizeof *h); }
void heapHistPush(HeapHist*, uint32_t) {}
void heapHistSummary(const HeapHist*, uint32_t*, uint8_t* fn, uint32_t*, uint8_t* cn) { *fn = 0; *cn = 0; }
void heapEvLogInit(HeapEvLog* l) { memset(l, 0, sizeof *l); }
void heapEvLogStep(HeapEvLog*, uint32_t, uint16_t, const void*, const char*, int8_t) {}
unsigned heapEvLogCopy(const HeapEvLog*, HeapEvRec*, unsigned) { return 0; }
void heapTlsWatchInit(HeapTlsWatch* w, uint32_t) { memset(w, 0, sizeof *w); }
HeapTlsEvent heapTlsWatchStep(HeapTlsWatch*, const void*, const char*, uint32_t, uint32_t) { return HTE_NONE; }
void heapMinCapInit(HeapMinCap* c, uint32_t) { memset(c, 0, sizeof *c); }
bool heapMinCaptureWanted(HeapMinCap*, uint32_t, bool, bool) { return false; }
bool heapMinUnseen(HeapUnseen*, uint32_t, uint32_t, uint32_t, bool) { return false; }
uint32_t heapTrapPcFixup(uint32_t raw) { return raw; }
