// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flash_gate.h — keep FATFS operations from landing on top of each other
// (rule 22, review R2-C8).
//
// Every FATFS operation pays ~150-330 ms of blocked MSPI bus, during which
// the panel's DMA starves and the whole screen shakes (rule 23). The gate was
// built for three writers -- the route flush, the logo save/evict and the
// map's chunked write -- so that none started within a guard period of
// another. Since v7.3.0 the route table and the logos are RAM only, and the
// map cache is the one writer left: its chunked write still waits at its open
// (R3-C6) for the guard period after the map's own wipe, re-key or
// corrupt-file remove, and its later chunks never wait. No extra write
// anywhere: only timing moves. The multi-writer scenarios in
// tests/host/test_flash_gate.cpp stay as tests of the gate's arithmetic.
#pragma once
#include <stdint.h>

struct FlashGate {
  uint32_t lastOpMs;
  bool     any;          // an operation has been noted since boot
};

// How far ahead of a caller's `now` a note can be and still be a write from
// the same loop pass (R3-C2): the map notes millis(), the others pass the
// loop's `now`, taken earlier in the same pass. A note further ahead than
// this is one so old that the 32-bit clock wrapped, and reads as quiet.
// 5 s: the largest loop stalls measured are a ~330 ms flash write and a
// ~230 ms full flush (rules 20, 22), far inside it, and the residual misread after a 49.7-day silence -- busy for at
// most this long -- is no longer than rc2's. A pass that ever did exceed it
// would only stack one stall, the rc2 behaviour, never block a writer.
static const uint32_t kFlashGateSkewMs = 5000;

void flashGateInit(FlashGate& g);
void flashGateNote(FlashGate& g, uint32_t nowMs);
// True when no operation was noted within the last guardMs, and the last
// note is not a same-pass stamp ahead of nowMs. Wrap-safe in both directions.
bool flashGateQuiet(const FlashGate& g, uint32_t nowMs, uint32_t guardMs);

// R3-C6: a chunked write (the map's) STARTS only on a quiet bus, like every
// other writer, so its first chunk cannot land right behind a logo save or a
// route flush. Once open, its later chunks never wait: they are one write,
// and a half-written file must not sit open while others take the bus.
enum FlashWriteStep { FLASHW_WAIT, FLASHW_OPEN, FLASHW_CHUNK };
FlashWriteStep flashGateWriteStep(const FlashGate& g, bool opened, uint32_t nowMs,
                                  uint32_t guardMs);
