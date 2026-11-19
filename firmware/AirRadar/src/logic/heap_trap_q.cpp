// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap_q.cpp — RED STUB: RC8's hand-over (79bb63f) expressed in the new
// API, so the burst tests can be seen failing against RC8's behaviour. One
// slot of each kind, printed snapshot first, then end, then session, each
// with its own cursor (heaptrap_print.cpp's printSnapshot / printRecords
// order); a deeper capture takes any free slot. Replaced by the fix.
#include "heap_trap_q.h"
#include "heap_trap.h"
#include <string.h>

static unsigned s_line[HOK_N];   // RC8's per-kind cursors (s_snapLine, s_endLine)

void heapHoInit(HeapHandover* h) {
  memset(h, 0, sizeof *h);
  for (unsigned k = 0; k < HOK_N; ++k) h->q[k].cap = 1;
  memset(s_line, 0, sizeof s_line);
}

unsigned heapHoFree(const HeapHandover* h, uint8_t kind) {
  if (kind >= HOK_N) return 0;
  return h->q[kind].head == h->q[kind].tail ? 1 : 0;
}

unsigned heapHoPending(const HeapHandover* h, uint8_t kind) {
  if (kind >= HOK_N) return 0;
  return h->q[kind].head - h->q[kind].tail;
}

bool heapHoIdle(const HeapHandover* h) {
  for (unsigned k = 0; k < HOK_N; ++k)
    if (heapHoPending(h, (uint8_t)k)) return false;
  return true;
}

int heapHoReserve(HeapHandover* h, uint8_t kind, bool mustKeep) {
  if (kind >= HOK_N) return -1;
  return heapTrapSlotOffer(heapHoFree(h, kind) > 0, mustKeep, &h->overflow) ? 0 : -1;
}

void heapHoPublish(HeapHandover* h, uint8_t kind) {
  if (kind >= HOK_N) return;
  h->q[kind].head++;
}

void heapHoReaderInit(HeapHoReader* r) {
  memset(r, 0, sizeof *r);
  r->kind = HOK_NONE;
}

uint8_t heapHoReadNext(const HeapHandover* h, HeapHoReader* r, unsigned* slot) {
  for (unsigned k = 0; k < HOK_N; ++k) {
    if (!heapHoPending(h, (uint8_t)k)) continue;
    r->kind = (uint8_t)k;
    r->line = s_line[k];
    *slot = 0;
    return (uint8_t)k;
  }
  r->kind = HOK_NONE;
  return HOK_NONE;
}

void heapHoReadAdvance(HeapHoReader* r) {
  if (r->kind >= HOK_N) return;
  r->line++;
  s_line[r->kind] = r->line;
}

void heapHoReadDone(HeapHandover* h, HeapHoReader* r) {
  if (r->kind >= HOK_N) return;
  s_line[r->kind] = 0;
  h->q[r->kind].tail++;
  r->kind = HOK_NONE;
  r->line = 0;
}

HeapEvPlan heapTrapOnEvent(HeapHandover* h, uint8_t ev, bool haveBuffers,
                           uint8_t snapsThisEpisode) {
  HeapEvPlan p{false, false, 0, 0};
  switch (ev) {
    case HDE_ENTER:
    case HDE_DEEPER:
      p.capture = haveBuffers && heapHoReserve(h, HOK_SNAP, false) >= 0;
      break;
    case HDE_RECOVER:
      heapTrapSlotOffer(!haveBuffers || snapsThisEpisode > 0, true, &h->overflow);
      p.endRecord = heapHoReserve(h, HOK_END, true) >= 0;
      break;
    default:
      break;
  }
  return p;
}
