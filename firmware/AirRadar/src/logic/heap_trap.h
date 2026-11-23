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
#include "heap_trap_ctx.h"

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
  uint32_t lowestEver;    // airradar_heap_sampler_min_bytes: every sample, not
                          //  just dips (UINT32_MAX before the first)
};

void heapDipInit(HeapDip* d, uint32_t threshold, uint32_t hysteresis,
                 uint32_t deeperStep, uint8_t maxSnaps);
// One sample. Returns what the sampler must do about it.
HeapDipEvent heapDipStep(HeapDip* d, uint32_t freeBytes, uint32_t nowMs);
// The sampler took the snapshot an ENTER or DEEPER asked for, at freeBytes.
// Not calling it (no capture slot was free) leaves DEEPER asking.
void heapDipSnapTaken(HeapDip* d, uint32_t freeBytes);
// How many more captures the current (or just-ended) episode's fall earned
// and did not get: levels of deeperStep between the last capture and the
// lowest sample, within the maxSnaps budget. 0 for an episode with no
// capture at all (that is a lost capture, counted as an overflow) and for a
// null machine.
uint32_t heapDipDeeperMissed(const HeapDip* d);

// The loss rule for a hand-over slot (logic/heap_trap_q's rings). A record
// that MUST be kept (an episode's first snapshot, its end, a min capture, a
// session) and finds no free slot is lost, and counted in *overflow; an
// optional one (a DEEPER capture) is simply skipped. Returns whether to
// write the slot now. The only writer of the rings' overflow count (rule 18).
bool heapTrapSlotOffer(bool slotFree, bool mustKeep, uint32_t* overflow);

// ------------------------------------------------------- failed allocations
// Whether the hook read free internal RAM for a record, and if not, why.
// It never reads the largest block: that walks every block under the heap
// lock, in the failing task, once per failure (review round 1, sec-M1).
enum HeapFailHow : uint8_t {
  HFH_READ = 0,      // freeInt is the free internal RAM at the failure
  HFH_ISR,           // failed in an ISR: nothing read (flash code, maybe no cache)
  HFH_CACHE_OFF,     // a task with the flash cache off: nothing read (sec-L2)
  HFH_BUSY,          // the ring was full on entry: nothing read, to keep the
                     //  failing task's time short during a burst
  HFH_READ_SHALLOW,  // freeInt read, but the task's stack was too near its end
                     //  to unwind on (review round 2, R2-L4): no callers
  HFH_STACK_LOW,     // too little stack even for the free read (R3-L1): nothing read
};
// What the hook may do on this stack (a task context with the cache on and
// room in the ring): HFH_READ, HFH_READ_SHALLOW or HFH_STACK_LOW. sp is the
// stack pointer, stackStart the lowest address of the task's stack (it
// grows down; 0 = unknown, treated as no room).
HEAP_TRAP_IRAM uint8_t heapTrapHowForStack(uint32_t sp, uint32_t stackStart, uint32_t readMargin,
                                           uint32_t unwindMargin);

struct HeapFailRec {
  uint32_t ms;
  uint32_t size;          // requested bytes
  uint32_t caps;          // requested MALLOC_CAP_* bits
  uint32_t freeInt;       // free internal at the failure (0 unless HFH_READ)
  const char* func;       // the heap function's name, only if it is a literal
                          //  in flash (the device checks), else null
  uint8_t  how;           // HeapFailHow
  char     task[AR_HEAPTRAP_NAME_LEN];
  uint32_t pcs[AR_HEAPTRAP_PCS];   // raw return addresses above the heap, 0 = none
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
// An ISR record is named "isr" whatever task is passed. pcs may be null.
HEAP_TRAP_IRAM bool heapFailPush(HeapFailRing* r, uint32_t ms, uint32_t size, uint32_t caps,
                                 uint32_t freeInt, uint8_t how, const char* func,
                                 const char* task, const uint32_t* pcs, unsigned npcs);
// The hook's cheap pre-check: a push now would only be counted.
HEAP_TRAP_IRAM bool heapFailRingFull(const HeapFailRing* r);
// loop()'s half: look at the oldest waiting record, then drop it once it has
// been printed (or dropped by the print gate). Single consumer.
bool heapFailPeek(const HeapFailRing* r, HeapFailRec* out);
void heapFailDrop(HeapFailRing* r);
// Peek and drop in one: the oldest waiting record, or false.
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

enum HeapSnapKind : uint8_t {
  HSK_DIP = 0,     // a dip episode's capture: "[heap] dip #E.I"
  HSK_MIN,         // asked for by a new allocator minimum: "[heap] min #K"
};

struct HeapSnap {
  uint8_t  kind;          // HeapSnapKind
  uint32_t episode;       // HeapDip.episodes at the capture (HSK_MIN: its serial)
  uint8_t  index;         // 1 = the edge, 2.. = deeper
  uint32_t ms;
  uint32_t freeInt, largestInt, minInt, freePsram;
  uint16_t busy;          // HT_BUSY_*
  int8_t   tlsHolder;     // index into tasks, HT_TLS_FREE or HT_TLS_GONE
  char     tlsName[AR_HEAPTRAP_NAME_LEN];   // the holder as named at the grant, or ""
  uint8_t  tlsYield;      // an essential caller waits for the slot
  uint32_t tlsConn;       // airradar_tls_conn at the capture
  uint8_t  loopStage;     // core/stall.h StallStage, or HT_STAGE_NONE
  int8_t   webRoute;      // logic/web_policy.h WebRoute, or HT_ROUTE_NONE
  int8_t   sockets;       // lwIP sockets in use, -1 unknown
  uint8_t  socketsMax;
  uint16_t taskCount;     // tasks that existed
  uint16_t taskShown;     // tasks listed below (0: more than fit)
  uint8_t  walked;        // the task list was walked (only the first capture)
  // Review round 1, H2 and M2.
  uint32_t samplerLow;    // the lowest free the sampler has seen since boot
  uint32_t captureUs;     // this capture took, all of it
  uint32_t walkUs;        // of which the task walk (kernel lock held)
  uint32_t tlsAgeMs;      // how long the holder has held the TLS slot
  uint8_t  infoRead;      // heap_caps_get_info was taken (first capture only, R2-L3)
  uint32_t allocBlocks, freeBlocks, allocBytes;   // heap_caps_get_info, internal
  HeapHistView hist;      // the free history at the capture
  HeapEvLast last;        // each kind's last start and end (R2-M1)
  uint8_t  evN;
  HeapEvRec ev[AR_HEAPTRAP_SNAP_EVENTS];    // oldest first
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
// Line i of a snapshot: 0 the heap, 1 its blocks, 2 what was in flight,
// 3 and 4 the free history, 5 each kind's last start and end, then one per
// event, the task count, and one per task. Returns 0 past the last line.
size_t heapTrapFormatSnapLine(char* buf, size_t cap, const HeapSnap* s, unsigned i);
// An episode's end: line 0 "[heap] dip #E over after ...", then (with a
// history) the free history at the recovery, which covers the bottom and
// the rise (review round 2, code R2-L2). Returns 0 past the last line.
struct HeapEndRec {
  uint32_t episode, durMs, samples, low;
  uint32_t deeperMissed;  // deeper captures its fall earned and did not get
};
size_t heapTrapFormatEndLine(char* buf, size_t cap, const HeapEndRec* e, const HeapHistView* hist,
                             uint32_t minNow, unsigned i);
struct HeapMinLine {
  uint32_t minNow, freeNow, largestNow;
  bool largestRead;       // largestNow is from this moment (else printed n/a)
  uint16_t busy;
  const char* tlsHolder;  // null: the slot is free
  uint32_t tlsAgeMs;
  const char* webPath;    // the route loop() was serving when it fell, or null
  uint32_t samplerLow;    // the sampler's own lowest sample since boot
  bool unseen;            // under the dip threshold, and the sampler saw no dip
  bool captured;          // a capture was asked for: "[heap] min #K" follows
  uint32_t serial;        // K
};
size_t heapTrapFormatNewMin(char* buf, size_t cap, const HeapMinLine* m);
// A new low arrived while *pending (if waiting) had not yet left the print
// gate: take the new values, but keep the largest block already read (it is
// a heap walk; review round 2, R2-L2) and any capture it announced (R2-L5).
void heapMinLineMerge(HeapMinLine* pending, bool waiting, const HeapMinLine* fresh);
// "[heap] tls session #N name: lowest free L in D ms" for the session that ended.
size_t heapTrapFormatTlsSession(char* buf, size_t cap, const HeapTlsWatch* w);
size_t heapTrapFormatArmed(char* buf, size_t cap, bool snapshotBuffers);
// Once: the steady heap a dip's block counts are read against (review round
// 3, code R3-L3), at the first idle moment -- no network task busy, no TLS
// holder -- after atMs, or at atMs + giveUpMs regardless (round 4, R4-L2).
enum HeapBaselineDue : uint8_t { HBD_NOT_YET, HBD_IDLE, HBD_GAVE_UP };
HeapBaselineDue heapBaselineDue(uint32_t nowMs, uint32_t atMs, uint32_t giveUpMs, uint16_t busy,
                                bool tlsHeld);
struct HeapBaseline {
  uint32_t ms, freeInt, largest, allocBlocks, allocBytes, freeBlocks;
  uint16_t busy;          // HT_BUSY_* when it was taken
  const char* tlsHolder;  // null: the slot was free
  uint32_t tlsAgeMs;
  bool notIdle;           // taken at the give-up time, not an idle moment
};
size_t heapTrapFormatBaseline(char* buf, size_t cap, const HeapBaseline* b);
