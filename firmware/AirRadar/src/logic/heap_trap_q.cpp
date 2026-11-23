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
static_assert(AR_HEAPTRAP_EDGE_GUARANTEE >= 1 &&
                  AR_HEAPTRAP_SNAP_SLOTS >= AR_HEAPTRAP_EDGE_GUARANTEE + AR_HEAPTRAP_SNAPS_PER_DIP - 1,
              "the edges of EDGE_GUARANTEE episodes fit, and a lone dip still gets all its "
              "captures beside them");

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

// Edges waiting in the capture ring (marked at publish; only the slots
// between tail and head are read, and those were marked before the head).
static unsigned pendingEdges(const HeapHandover* h) {
  const HeapQ* q = &h->q[HOK_SNAP];
  const uint32_t head = loadAcq(&q->head);
  unsigned n = 0;
  for (uint32_t i = loadAcq(&q->tail); i != head; ++i) n += h->snapFirst[i % q->cap] ? 1u : 0u;
  return n;
}

// The slots that must stay free for the edges of the next episodes: the
// guarantee covers EDGE_GUARANTEE edges in a row, and every edge already
// waiting is one of them. Conservative: an edge already printed no longer
// counts, so its episode's next one is held a slot again.
unsigned heapHoSpare(const HeapHandover* h) {
  const unsigned free = heapHoFree(h, HOK_SNAP);
  const unsigned edges = pendingEdges(h);
  const unsigned held = edges < AR_HEAPTRAP_EDGE_GUARANTEE ? AR_HEAPTRAP_EDGE_GUARANTEE - edges : 0;
  return free > held ? free - held : 0;
}

int heapHoReserveMin(HeapHandover* h) {
  if (!heapTrapSlotOffer(heapHoSpare(h) > 0, true, &h->overflow)) return -1;   // L-2
  return (int)(h->q[HOK_SNAP].head % h->q[HOK_SNAP].cap);
}

void heapHoPublish(HeapHandover* h, uint8_t kind, bool firstCapture) {
  if (kind >= HOK_N) return;
  HeapQ* q = &h->q[kind];
  const unsigned slot = q->head % q->cap;
  q->seq[slot] = h->seq++;
  if (kind == HOK_SNAP) h->snapFirst[slot] = firstCapture ? 1 : 0;
  storeRel(&q->head, q->head + 1);                  // the record, then its ring's head,
  storeRel(&h->published, h->seq);                  //  then the count loop() scans under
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
  // Only records numbered below `published`, read BEFORE the scan: each of
  // those had its ring's head stored before `published` was, so all of them
  // are visible to the scan, and the oldest of them is the oldest pending.
  // A record published while the rings are being read waits for the next
  // call (review round 1, L-1: its capture may be in a ring already read).
  const uint32_t published = loadAcq(&h->published);
  uint8_t best = HOK_NONE;
  uint32_t bestSeq = 0;
  for (uint8_t k = 0; k < HOK_N; ++k) {
    const HeapQ* q = &h->q[k];
    if (!used(q)) continue;
    const uint32_t s = q->seq[q->tail % q->cap];
    if ((int32_t)(s - published) >= 0) continue;   // wrap-safe: published after the read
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
  const uint8_t snapsThisEpisode = d ? d->snaps : 0;
  HeapEvPlan p{false, false, 0, 0, 0};
  int slot = -1;
  switch (ev) {
    case HDE_ENTER:
    case HDE_DEEPER:
      if (!haveBuffers || !d) break;
      // An edge (the episode has no capture yet) may take any free slot; if
      // there is none it is not lost yet -- heapDipStep asks again on the next
      // sample. A deeper capture is optional and takes only a spare slot, one
      // beyond those held for the next episodes' edges; one it cannot get is
      // counted at the episode's end (heapDipDeeperMissed).
      if (snapsThisEpisode > 0 && heapHoSpare(h) == 0) break;
      slot = heapHoReserve(h, HOK_SNAP, false);
      p.capture = slot >= 0;
      if (p.capture) p.snapSlot = (uint8_t)slot;
      break;
    case HDE_RECOVER:
      // An episode that ended with no capture lost it -- unless there were no
      // buffers, which the boot line already reported (or no machine to ask).
      heapTrapSlotOffer(!haveBuffers || !d || snapsThisEpisode > 0, true, &h->overflow);
      if (haveBuffers) {
        p.deeperMissed = heapDipDeeperMissed(d);       // M-2: apart from the losses
        h->deeperSkipped += p.deeperMissed;
      }
      slot = heapHoReserve(h, HOK_END, true);
      p.endRecord = slot >= 0;
      if (p.endRecord) p.endSlot = (uint8_t)slot;
      break;
    default:
      break;
  }
  return p;
}
