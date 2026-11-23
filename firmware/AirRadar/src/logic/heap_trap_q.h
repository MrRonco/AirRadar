// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap_q.h — the heap trap's hand-over from the sampler to loop()
// (rule 44): what a dip episode's events ask for, where each record waits
// until it is printed, and the order loop() prints them in.
//
// RC8's 24 h soak (HIL 32 b) lost a dip: route TLS session #348 collapsed
// three times in about 2 s, and the third began while the ONE snapshot slot
// still held the second's capture, which loop() was printing through the
// gate (about 40 lines over ~2 s). Dips cluster, so the hand-over is a set of
// small rings instead of single slots:
//
//   * HOK_SNAP: AR_HEAPTRAP_SNAP_SLOTS captures (the snapshots, in PSRAM),
//     of which the edges of AR_HEAPTRAP_EDGE_GUARANTEE episodes in a row
//     are never crowded out by deeper captures (review round 1, M-1);
//   * HOK_END:  AR_HEAPTRAP_END_SLOTS episode end records;
//   * HOK_SESS: AR_HEAPTRAP_SESS_SLOTS low TLS-session records.
//
// One producer, the sampler task, writes an entry and then publishes it with
// a release store of the ring's head; one consumer, loop(), reads the head
// with an acquire load, prints the entry and hands it back with a release
// store of the tail. Every published entry carries a sequence number taken
// from one counter, so loop() prints the three rings as one stream in the
// order the records were made: an episode's end is made after its captures,
// so it can never print before them, and the next episode's capture after
// that end.
//
// Loss stays counted (rule 18): a record that must be kept and finds its
// ring full is counted in `overflow`, which heapTrapSlotOffer() alone writes.
//
// Plain C++17 like the rest of logic/: no Arduino, FreeRTOS or LVGL. The
// __atomic builtins are the compiler's, not a library's.
#pragma once
#include <stdint.h>
#include "../config.h"

enum HeapOutKind : uint8_t {
  HOK_SNAP = 0,    // a capture: "[heap] dip #E.I" or "[heap] min #K"
  HOK_END,         // an episode's end: "[heap] dip #E over ..."
  HOK_SESS,        // a TLS session that went low: "[heap] tls session #N ..."
  HOK_N,
  HOK_NONE = 0xFF,
};

// One single-producer, single-consumer ring of slot indices.
struct HeapQ {
  uint32_t head;                     // entries published (the sampler only)
  uint32_t tail;                     // entries handed back (loop() only)
  uint8_t  cap;                      // 1..AR_HEAPTRAP_Q_MAX
  uint32_t seq[AR_HEAPTRAP_Q_MAX];   // each slot's place in the stream
};

struct HeapHandover {
  HeapQ    q[HOK_N];
  uint32_t seq;          // the next record's number (the sampler only)
  uint32_t published;    // records published so far = seq, stored LAST with
                         //  release semantics (review round 1, L-1)
  uint8_t  snapFirst[AR_HEAPTRAP_Q_MAX];   // capture slot holds an episode's edge
  uint32_t overflow;     // records lost on a full ring: part of
                         //  airradar_heaptrap_overflow_total (rule 18:
                         //  written through heapTrapSlotOffer only)
  uint32_t deeperSkipped;   // airradar_heaptrap_deeper_skipped_total (rule 18:
                            //  written in heapTrapOnEvent only)
};
struct HeapDip;

void heapHoInit(HeapHandover* h);
// Slots of `kind` free for the sampler to write. 0 for an unknown kind.
unsigned heapHoFree(const HeapHandover* h, uint8_t kind);
// Records of `kind` waiting for loop(). 0 for an unknown kind.
unsigned heapHoPending(const HeapHandover* h, uint8_t kind);
// Nothing waits in any ring.
bool heapHoIdle(const HeapHandover* h);
// The sampler wants to write a record of `kind`: the slot to write, or -1
// when the ring is full -- counted in overflow when the record had to be
// kept (mustKeep), skipped silently when it was optional.
int heapHoReserve(HeapHandover* h, uint8_t kind, bool mustKeep);
// The sampler has written the slot heapHoReserve() gave: number it and hand
// it to loop() (release store of the head, LAST).
// firstCapture: a capture that is its episode's edge (index 1 of a dip).
void heapHoPublish(HeapHandover* h, uint8_t kind, bool firstCapture = false);
// Free capture slots beyond those held for the edges of the next
// AR_HEAPTRAP_EDGE_GUARANTEE episodes: what a deeper or min capture may use.
unsigned heapHoSpare(const HeapHandover* h);
// A new-minimum capture: a spare capture slot, or -1 counted as a loss.
int heapHoReserveMin(HeapHandover* h);

// What loop() is printing: the entry (kind, slot, sequence number) and the
// next line of it. One entry is printed at a time, start to end.
struct HeapHoReader {
  uint8_t  kind;         // HOK_NONE: nothing in hand
  uint8_t  slot;
  uint32_t seq;
  unsigned line;
};
void heapHoReaderInit(HeapHoReader* r);
// The entry to print now, oldest first across the rings, with r->line the
// line to format. Returns its kind (HOK_NONE: nothing waits) and sets *slot.
uint8_t heapHoReadNext(const HeapHandover* h, HeapHoReader* r, unsigned* slot);
// The current line went out (or was dropped by the print gate).
void heapHoReadAdvance(HeapHoReader* r);
// The formatter has no more lines for this entry: hand its slot back.
void heapHoReadDone(HeapHandover* h, HeapHoReader* r);

// --------------------------------------------------- episode event -> plan
struct HeapEvPlan {
  bool capture;      // take a snapshot into snapSlot now
  bool endRecord;    // write the episode's end record into endSlot now
  uint8_t snapSlot, endSlot;
  uint32_t deeperMissed;   // RECOVER: deeper captures this episode did not get
};
// ev is a HeapDipEvent and d the dip machine that produced it (its snaps,
// and at RECOVER the depth its fall reached). An edge capture (ENTER, or a
// DEEPER while the episode has none yet) may take any free slot; one that
// finds none is retried on the next sample, not lost. A deeper capture is
// optional and takes only a spare slot (heapHoSpare), so the edges of
// AR_HEAPTRAP_EDGE_GUARANTEE episodes in a row always fit however deep the
// earlier ones went; the deeper captures an episode earned and did not get
// are counted in h->deeperSkipped and returned in deeperMissed, apart from
// the losses. An episode that ends with no capture at all (when there are
// buffers to capture into) and an end record that finds its ring full are
// losses, counted in h->overflow. The caller writes the slots and then
// calls heapHoPublish() for each.
HeapEvPlan heapTrapOnEvent(HeapHandover* h, uint8_t ev, bool haveBuffers, const HeapDip* d);
