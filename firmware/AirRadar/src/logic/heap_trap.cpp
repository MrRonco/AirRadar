// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap.cpp — RED stubs: the trap does nothing yet (RC7's behaviour).
#include "heap_trap.h"
#include <string.h>

void heapDipInit(HeapDip* d, uint32_t, uint32_t, uint32_t, uint8_t) { memset(d, 0, sizeof *d); }
HeapDipEvent heapDipStep(HeapDip*, uint32_t, uint32_t) { return HDE_NONE; }
void heapDipSnapTaken(HeapDip*, uint32_t) {}
bool heapTrapSlotOffer(bool, bool, uint32_t*) { return false; }
void heapFailRingInit(HeapFailRing* r) { memset(r, 0, sizeof *r); }
bool heapFailPush(HeapFailRing*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, const char*,
                  const char*, bool) { return false; }
bool heapFailPop(HeapFailRing*, HeapFailRec*) { return false; }
void heapTrapCopyName(char* dst, size_t cap, const char*) { if (dst && cap) dst[0] = 0; }
void heapMinLogInit(HeapMinLog* m, uint32_t) { memset(m, 0, sizeof *m); }
bool heapMinLogStep(HeapMinLog*, uint32_t) { return false; }
const char* heapTrapRoutePath(int) { return ""; }
const char* heapTrapStageName(uint8_t) { return ""; }
size_t heapTrapPathCopy(char* dst, size_t cap, const char*) { if (dst && cap) dst[0] = 0; return 0; }
static size_t empty(char* b, size_t cap) { if (b && cap) b[0] = 0; return 0; }
size_t heapTrapFormatFail(char* b, size_t cap, const HeapFailRec*) { return empty(b, cap); }
size_t heapTrapFormatLost(char* b, size_t cap, uint32_t) { return empty(b, cap); }
size_t heapTrapFormatSnapLine(char* b, size_t cap, const HeapSnap*, unsigned) { return empty(b, cap); }
size_t heapTrapFormatRecover(char* b, size_t cap, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {
  return empty(b, cap);
}
size_t heapTrapFormatNewMin(char* b, size_t cap, uint32_t, uint32_t, uint32_t, uint16_t,
                            const char*, const char*) { return empty(b, cap); }
size_t heapTrapFormatArmed(char* b, size_t cap, bool) { return empty(b, cap); }
