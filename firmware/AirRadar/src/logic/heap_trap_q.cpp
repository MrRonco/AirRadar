// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap_q.cpp — see heap_trap_q.h (rule 44).
//
// Each ring is single-producer (the sampler task: head, seq[]) and
// single-consumer (loop(): tail). The producer writes a slot and only then
// stores the head with release semantics; the consumer loads the head with
// acquire semantics before it reads a slot, and stores the tail with
// release semantics only after it has finished with the slot, which the
// producer loads with acquire semantics before it reuses one. Indices are
// free-running counters (wrap-safe: the capacities are powers of two).
#include "heap_trap_q.h"
#include "heap_trap.h"
#include <string.h>

static_assert(AR_HEAPTRAP_Q_MAX <= 255, "a slot index is a uint8_t");
static_assert(AR_HEAPTRAP_SNAP_SLOTS >= 1 && AR_HEAPTRAP_SNAP_SLOTS <= AR_HEAPTRAP_Q_MAX &&
                  AR_HEAPTRAP_END_SLOTS >= 1 && AR_HEAPTRAP_END_SLOTS <= AR_HEAPTRAP_Q_MAX &&
                  AR_HEAPTRAP_SESS_SLOTS >= 1 && AR_HEAPTRAP_SESS_SLOTS <= AR_HEAPTRAP_Q_MAX,
              "every hand-over ring holds 1..Q_MAX records");
static_assert((AR_HEAPTRAP_SNAP_SLOTS & (AR_HEAPTRAP_SNAP_SLOTS - 1)) == 0 &&
                  (AR_HEAPTRAP_END_SLOTS & (AR_HEAPTRAP_END_SLOTS - 1)) == 0 &&
                  (AR_HEAPTRAP_SESS_SLOTS & (AR_HEAPTRAP_SESS_SLOTS - 1)) == 0,
              "a ring's capacity is a power of two, or the slot index jumps at the "
              "counter's wrap and reuses a slot still waiting to be printed");
static_assert(AR_HEAPTRAP_EDGE_RESERVE < AR_HEAPTRAP_SNAP_SLOTS,
              "a deeper capture must be able to take some slot");

static inline uint32_t loadAcq(const uint32_t* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void storeRel(uint32_t* p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

void heapHoInit(HeapHandover* h) {
  memset(h, 0, sizeof *h);
  h->q[HOK_SNAP].cap = AR_HEAPTRAP_SNAP_SLOTS;
  h->q[HOK_END].cap = AR_HEAPTRAP_END_SLOTS;
  h->q[HOK_SESS].cap = AR_HEAPTRAP_SESS_SLOTS;
}

static unsigned used(const HeapQ* q) { return loadAcq(&q->head) - loadAcq(&q->tail); }

unsigned heapHoFree(const HeapHandover* h, uint8_t kind) {
  if (kind >= HOK_N) return 0;
  const unsigned u = used(&h->q[kind]);
  return u < h->q[kind].cap ? h->q[kind].cap - u : 0;
}

unsigned heapHoPending(const HeapHandover* h, uint8_t kind) {
  return kind < HOK_N ? used(&h->q[kind]) : 0;
}

bool heapHoIdle(const HeapHandover* h) {
  for (unsigned k = 0; k < HOK_N; ++k)
    if (used(&h->q[k])) return false;
  return true;
}

int heapHoReserve(HeapHandover* h, uint8_t kind, bool mustKeep) {
  if (kind >= HOK_N) return -1;
  if (!heapTrapSlotOffer(heapHoFree(h, kind) > 0, mustKeep, &h->overflow)) return -1;
  return (int)(h->q[kind].head % h->q[kind].cap);   // head: only this side writes it
}

unsigned heapHoSpare(const HeapHandover* h) {           // RED stub: round 0's reserve
  const unsigned f = heapHoFree(h, HOK_SNAP);
  return f > AR_HEAPTRAP_EDGE_RESERVE ? f - AR_HEAPTRAP_EDGE_RESERVE : 0;
}

int heapHoReserveMin(HeapHandover* h) { return heapHoReserve(h, HOK_SNAP, true); }   // RED stub

void heapHoPublish(HeapHandover* h, uint8_t kind, bool) {
  if (kind >= HOK_N) return;
  HeapQ* q = &h->q[kind];
  q->seq[q->head % q->cap] = h->seq++;
  storeRel(&q->head, q->head + 1);                  // published last
}

void heapHoReaderInit(HeapHoReader* r) {
  memset(r, 0, sizeof *r);
  r->kind = HOK_NONE;
}

uint8_t heapHoReadNext(const HeapHandover* h, HeapHoReader* r, unsigned* slot) {
  // The entry in hand stays in hand until it is done: anything published
  // since is newer, so it could not come first anyway.
  if (r->kind < HOK_N && used(&h->q[r->kind])) {
    *slot = r->slot;
    return r->kind;
  }
  uint8_t best = HOK_NONE;
  uint32_t bestSeq = 0;
  for (uint8_t k = 0; k < HOK_N; ++k) {
    const HeapQ* q = &h->q[k];
    if (!used(q)) continue;
    const uint32_t s = q->seq[q->tail % q->cap];
    if (best == HOK_NONE || (int32_t)(s - bestSeq) < 0) {   // wrap-safe: oldest first
      best = k;
      bestSeq = s;
    }
  }
  r->kind = best;
  r->line = 0;
  if (best == HOK_NONE) return HOK_NONE;
  r->seq = bestSeq;
  r->slot = (uint8_t)(h->q[best].tail % h->q[best].cap);
  *slot = r->slot;
  return best;
}

void heapHoReadAdvance(HeapHoReader* r) {
  if (r->kind < HOK_N) r->line++;
}

void heapHoReadDone(HeapHandover* h, HeapHoReader* r) {
  if (r->kind >= HOK_N) return;
  HeapQ* q = &h->q[r->kind];
  if (used(q)) storeRel(&q->tail, q->tail + 1);     // the slot is the sampler's again
  r->kind = HOK_NONE;
  r->line = 0;
}

// ================================================ episode event -> plan

HeapEvPlan heapTrapOnEvent(HeapHandover* h, uint8_t ev, bool haveBuffers, const HeapDip* d) {
  const uint8_t snapsThisEpisode = d ? d->snaps : 1;
  HeapEvPlan p{false, false, 0, 0, 0};
  int slot = -1;
  switch (ev) {
    case HDE_ENTER:
    case HDE_DEEPER:
      if (!haveBuffers) break;
      // An edge (the episode has no capture yet) may take the last slot; if
      // there is none it is not lost yet -- heapDipStep asks again on the next
      // sample. A deeper capture is optional, and leaves the reserve for the
      // next episode's edge: the end record's history covers the bottom.
      if (snapsThisEpisode > 0 && heapHoFree(h, HOK_SNAP) <= AR_HEAPTRAP_EDGE_RESERVE) break;
      slot = heapHoReserve(h, HOK_SNAP, false);
      p.capture = slot >= 0;
      if (p.capture) p.snapSlot = (uint8_t)slot;
      break;
    case HDE_RECOVER:
      // An episode that ended with no capture lost it -- unless there were no
      // buffers, which the boot line already reported.
      heapTrapSlotOffer(!haveBuffers || snapsThisEpisode > 0, true, &h->overflow);
      slot = heapHoReserve(h, HOK_END, true);
      p.endRecord = slot >= 0;
      if (p.endRecord) p.endSlot = (uint8_t)slot;
      break;
    default:
      break;
  }
  return p;
}
