// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap.h — the internal-heap trap's decisions and its console text
// (rule 44).
//
// RC7's 24 h soak: airradar_heap_min fell from 26,344 to 744 B between two
// 2 s samples, and nothing on the device could say what held ~151 KB of
// internal RAM at that instant. svc/heaptrap runs three probes; this module
// is everything about them that does not need the chip:
//
//   * HeapDip, the dip episode: arm, fall below the threshold (one episode,
//     counted once), track the lowest sample, ask for a snapshot at the edge
//     and again each time it goes AR_HEAPTRAP_DEEPER_BYTES deeper, and
//     re-arm only once free is back above threshold + hysteresis.
//   * HeapFailRing, the failed-allocation queue. The push runs inside the
//     heap's alloc-failed hook -- in the failing task, maybe in an ISR, maybe
//     while the cache is off -- so it only writes fixed fields into a static
//     slot. On the device it is placed in IRAM (HEAP_TRAP_IRAM) and the
//     caller holds a portMUX around it.
//   * HeapMinLog, the "new minimum" watermark log, and the slot rule that
//     counts a snapshot that could not be taken as an overflow.
//   * The formatters. They write sizes, counts, task names and fixed route
//     paths only. A path is cut at the first '?' or '#' and anything outside
//     [A-Za-z0-9/._()-] becomes '_', so no query string can reach the console
//     even if a caller passes one.
//
// Plain C++17: no Arduino, FreeRTOS or LVGL. Times are millis() values and
// every comparison is wrap-safe.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../config.h"

// Code the alloc-failed hook runs. On the device the hook can be called with
// the flash cache disabled, so it must execute from IRAM; the section name is
// the one IDF's IRAM_ATTR maps (.iram1.*), spelled out because logic/ may not
// include esp_attr.h.
#if defined(ESP_PLATFORM)
#define HEAP_TRAP_IRAM __attribute__((section(".iram1.heaptrap"), noinline))
#else
#define HEAP_TRAP_IRAM
#endif

static_assert((AR_HEAPTRAP_RING & (AR_HEAPTRAP_RING - 1)) == 0,
              "AR_HEAPTRAP_RING must be a power of two: the hook's index is a mask, "
              "never a division");

// ---------------------------------------------------------------- dip episode
enum HeapDipEvent : uint8_t {
  HDE_NONE = 0,
  HDE_ENTER,     // first sample below the threshold: a new episode, snapshot
  HDE_DEEPER,    // still below and DEEPER bytes under the last capture: snapshot
  HDE_RECOVER,   // back at threshold + hysteresis: the episode is over
};

struct HeapDip {
  uint32_t threshold;     // below this is a dip
  uint32_t rearmAt;       // at or above this the episode ends
  uint32_t deeperStep;
  uint8_t  maxSnaps;
  bool     below;         // inside an episode
  uint8_t  snaps;         // captures taken this episode
  uint32_t startMs;
  uint32_t samples;       // samples taken this episode
  uint32_t snapFree;      // free at the last capture
  // Read by /metrics (rule 18: each written in heapDipStep only).
  uint32_t episodes;      // airradar_heap_dips_total
  uint32_t lastLow;       // airradar_heap_dip_low_bytes: lowest sample of the
                          //  current or last episode, 0 before the first
  uint32_t lastDurMs;     // the last finished episode, ENTER to RECOVER
  uint32_t lastSamples;
};

void heapDipInit(HeapDip* d, uint32_t threshold, uint32_t hysteresis,
                 uint32_t deeperStep, uint8_t maxSnaps);
// One sample. Returns what the sampler must do about it.
HeapDipEvent heapDipStep(HeapDip* d, uint32_t freeBytes, uint32_t nowMs);
// The sampler took the snapshot an ENTER or DEEPER asked for, at freeBytes.
// Not calling it (the slot was still being printed) leaves DEEPER asking.
void heapDipSnapTaken(HeapDip* d, uint32_t freeBytes);

// A one-deep hand-over slot (snapshot, or episode end). The producer may
// write it only when loop() has drained it. A capture that MUST be kept (an
// episode's first snapshot, its end) and finds the slot full is lost, and
// counted in *overflow; a DEEPER retry is simply skipped. Returns whether to
// write the slot now.
bool heapTrapSlotOffer(bool slotFree, bool mustKeep, uint32_t* overflow);

// ------------------------------------------------------- failed allocations
struct HeapFailRec {
  uint32_t ms;
  uint32_t size;          // requested bytes
  uint32_t caps;          // requested MALLOC_CAP_* bits
  uint32_t freeInt;       // free internal at the failure (0 when isr)
  uint32_t largestInt;    // largest internal block (0 when isr)
  const char* func;       // the heap function's name, only if it is a literal
                          //  in flash (the device checks), else null
  uint8_t  isr;           // failed in an ISR: free/largest were not read
  char     task[AR_HEAPTRAP_NAME_LEN];
};

struct HeapFailRing {
  HeapFailRec rec[AR_HEAPTRAP_RING];
  uint32_t head;          // records pushed and kept
  uint32_t tail;          // records popped
  // Read by /metrics; written in heapFailPush only.
  uint32_t total;         // airradar_alloc_failed_total: every failure
  uint32_t lastSize;      // airradar_alloc_failed_last_size
  uint32_t overflow;      // failures dropped on a full ring
};

void heapFailRingInit(HeapFailRing* r);
// The hook's half. Writes the record into the next slot, or counts it as an
// overflow when AR_HEAPTRAP_RING records are waiting. Never blocks, never
// allocates, never calls out. Returns whether the record was kept.
HEAP_TRAP_IRAM bool heapFailPush(HeapFailRing* r, uint32_t ms, uint32_t size, uint32_t caps,
                                 uint32_t freeInt, uint32_t largestInt, const char* func,
                                 const char* task, bool isr);
// loop()'s half: the oldest waiting record, or false.
bool heapFailPop(HeapFailRing* r, HeapFailRec* out);
// Bounded copy of a task name: at most cap-1 bytes, always NUL-terminated,
// a null source reads "?". Any byte outside printable ASCII becomes '?'.
HEAP_TRAP_IRAM void heapTrapCopyName(char* dst, size_t cap, const char* src);

// ----------------------------------------------------- watermark (new min)
struct HeapMinLog {
  uint32_t floor;         // log only below this
  uint32_t lastLogged;    // UINT32_MAX until the first line
};
void heapMinLogInit(HeapMinLog* m, uint32_t floor);
// True when minNow is under the floor and lower than the last value logged.
bool heapMinLogStep(HeapMinLog* m, uint32_t minNow);

// ----------------------------------------------------------- the snapshot
// What was in flight (core/stall.h's BUSY_* bits, same values).
#define HT_BUSY_FEEDER 0x01
#define HT_BUSY_ROUTE  0x02
#define HT_BUSY_WX     0x04
#define HT_BUSY_ISS    0x08
#define HT_BUSY_LOGO   0x10
#define HT_BUSY_MAP    0x20

#define HT_STAGE_NONE  0xFF        // loop() between named stages
#define HT_ROUTE_NONE  (-1)        // in the web stage, before any handler
#define HT_TLS_FREE    (-1)        // nobody holds the TLS slot
#define HT_TLS_GONE    (-2)        // a holder not in the task list

struct HeapTaskRec {
  char     name[AR_HEAPTRAP_NAME_LEN];
  uint32_t hwm;           // stack high-water mark, bytes never used
  uint8_t  state;         // eTaskState: 0 running .. 4 deleted, else invalid
  uint8_t  prio;
  int8_t   core;          // 0, 1, or -1 for no affinity
  uint8_t  extStack;      // the stack is in PSRAM
};

struct HeapSnap {
  uint32_t episode;       // HeapDip.episodes at the capture
  uint8_t  index;         // 1 = the edge, 2.. = deeper
  uint32_t ms;
  uint32_t freeInt, largestInt, minInt, freePsram;
  uint16_t busy;          // HT_BUSY_*
  int8_t   tlsHolder;     // index into tasks, HT_TLS_FREE or HT_TLS_GONE
  uint8_t  tlsYield;      // an essential caller waits for the slot
  uint32_t tlsConn;       // airradar_tls_conn at the capture
  uint8_t  loopStage;     // core/stall.h StallStage, or HT_STAGE_NONE
  int8_t   webRoute;      // logic/web_policy.h WebRoute, or HT_ROUTE_NONE
  int8_t   sockets;       // lwIP sockets in use, -1 unknown
  uint8_t  socketsMax;
  uint16_t taskCount;     // tasks that existed
  uint16_t taskShown;     // tasks listed below (0: more than fit)
  HeapTaskRec tasks[AR_HEAPTRAP_MAX_TASKS];
};

// A fixed literal path for each logic/web_policy.h route ("(request)" for
// HT_ROUTE_NONE, "?" for anything else). Never the request's own URI.
const char* heapTrapRoutePath(int route);
// core/stall.h's stage names, or "loop" for HT_STAGE_NONE.
const char* heapTrapStageName(uint8_t stage);
// Copy a path for the console: cut at '?' or '#', every byte outside
// [A-Za-z0-9/._()-] replaced by '_', at most cap-1 bytes. Returns the length.
size_t heapTrapPathCopy(char* dst, size_t cap, const char* path);

// Every formatter writes one or more whole lines, each ending in '\n', into
// buf (always NUL-terminated, truncated to fit) and returns the length.
size_t heapTrapFormatFail(char* buf, size_t cap, const HeapFailRec* r);
size_t heapTrapFormatLost(char* buf, size_t cap, uint32_t lost);
// Line i of a snapshot: 0 the heap, 1 what was in flight, 2 the task count,
// 3.. one task each. Returns 0 past the last line.
size_t heapTrapFormatSnapLine(char* buf, size_t cap, const HeapSnap* s, unsigned i);
size_t heapTrapFormatRecover(char* buf, size_t cap, uint32_t episode, uint32_t durMs,
                             uint32_t samples, uint32_t low, uint32_t minNow);
// webPath: the route loop() was serving when the minimum fell, or null.
size_t heapTrapFormatNewMin(char* buf, size_t cap, uint32_t minNow, uint32_t freeNow,
                            uint32_t largestNow, uint16_t busy, const char* tlsHolder,
                            const char* webPath);
size_t heapTrapFormatArmed(char* buf, size_t cap, bool snapshotBuffers);
