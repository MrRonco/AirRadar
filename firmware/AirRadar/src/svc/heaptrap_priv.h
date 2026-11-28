// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heaptrap_priv.h — state shared by svc/heaptrap.cpp (the hook and the
// sampler) and svc/heaptrap_print.cpp (loop's printing). Not for anyone else.
//
// Ownership (rule 44): the hook writes only ring (under ringMux); the
// sampler writes dip, ctx, the snapshots, the end records and the session
// records, each into a slot logic/heap_trap_q gave it, and publishes the slot
// LAST (a release store of that ring's head); loop() reads a slot only after
// an acquire load of the head, and hands it back (a release store of the
// tail) when it has printed it. loop() writes stage, route, minCapWanted and
// its own print state.
#pragma once
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include "../logic/heap_trap.h"
#include "../logic/heap_trap_ctx.h"
#include "../logic/heap_trap_q.h"

struct HeapTrapCtx {            // PSRAM: the sampler's own history (review H2)
  HeapHist hist;
  HeapEvLog ev;
  HeapTlsWatch tls;
  HeapTlsWatch sessOut[AR_HEAPTRAP_SESS_SLOTS];   // the session records
  HeapHistView endHist[AR_HEAPTRAP_END_SLOTS];    // the history at each end (code R2-L2)
};

struct HeapTrapShared {
  HeapFailRing ring;            // internal .bss: the hook's only data
  portMUX_TYPE ringMux;
  HeapDip dip;
  HeapSnap* snaps;              // PSRAM: AR_HEAPTRAP_SNAP_SLOTS captures
  HeapTrapCtx* ctx;             // PSRAM
  HeapHandover ho;              // the rings' indices and order, and their losses
                                //  (ho.overflow: written through heapTrapSlotOffer only)
  HeapEndRec end[AR_HEAPTRAP_END_SLOTS];   // the end records (endHist beside them, in ctx)
  bool minCapWanted;
  uint32_t minSerial;           // the "[heap] min #K" being asked for
  volatile uint8_t stage;
  volatile int8_t route;
#if AR_HEAPTRAP_SELFTEST
  uint32_t pollN, pollSumUs, pollMaxUs;   // the sampler's own cost (HIL 32 a)
#endif
};
extern HeapTrapShared g_ht;

inline bool htLoadAcq(const bool* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
inline void htStoreRel(bool* p, bool v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

uint16_t heapTrapBusyNow();
// heaptrap_print.cpp: set up the print gate and print the armed line; the
// gate's dropped lines (part of the overflow metric).
void heapTrapPrintBegin(bool snapshotBuffers);
uint32_t heapTrapPrintDropped();
