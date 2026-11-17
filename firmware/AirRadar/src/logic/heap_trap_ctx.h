// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap_ctx.h — the heap trap's context and pacing decisions (rule 44,
// review round 1): everything that says WHEN to print, WHAT the sampler saw
// around a dip, and what to do about each episode event.
//
//   * HeapPrintGate (H1): a non-blocking, rate-limited console. loop() asks
//     before every line; a line is written only within the pass and
//     per-second budgets and only when the console can take it whole, and a
//     line the console keeps refusing is dropped and counted, never waited on.
//   * heapTrapOnEvent (M5): what an episode event means for the hand-over
//     slots -- capture now, write the end record, or count a loss.
//   * HeapHist, HeapEvLog, HeapTlsWatch (H2): the sampler's free-heap
//     history, its log of task / TLS / web transitions, and the lowest free
//     of each TLS session. Each has exactly one writer, the sampler task, so
//     none needs a lock: the snapshot that reads them is taken by that same
//     task.
//   * HeapMinCap and heapMinUnseen (M1, H2.6): when a new low of the
//     allocator's minimum asks for a capture, and when it is a dip the
//     sampler never saw.
//
// Plain C++17 like the rest of logic/: no Arduino, FreeRTOS or LVGL.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../config.h"

// ------------------------------------------------------------ print gate
enum HeapPrintVerdict : uint8_t {
  HPV_WRITE = 0,   // write the line now
  HPV_WAIT,        // keep it for a later pass (budget spent, or no room yet)
  HPV_DROP,        // the console has refused it for staleMs: discard, counted
};

struct HeapPrintGate {
  uint8_t  perPass;
  uint16_t perSec;
  uint32_t staleMs;
  uint8_t  passUsed;      // lines this pass
  uint32_t winStart;      // the current one-second window
  uint16_t winUsed;
  bool     waiting;       // the line at the head has been refused for room
  uint32_t waitSince;
  uint32_t dropped;       // lines discarded (airradar_heaptrap_overflow_total)
};

void heapPrintGateInit(HeapPrintGate* g, uint8_t perPass, uint16_t perSec, uint32_t staleMs);
// Start of a loop pass.
void heapPrintPassBegin(HeapPrintGate* g, uint32_t nowMs);
// May a len-byte line go out now? room is what the console takes without
// blocking, or -1 when a write cannot block (no host listening).
HeapPrintVerdict heapPrintAsk(HeapPrintGate* g, uint32_t nowMs, size_t len, int32_t room);

// --------------------------------------------------- episode event -> plan
struct HeapEvPlan {
  bool capture;     // take a snapshot into the slot now
  bool endRecord;   // write the episode's end record now
};
// ev is a HeapDipEvent. A capture that finds the slot busy is retried (the
// dip machine asks again); an episode that ends with no capture at all, and
// an end record that finds its slot busy, are losses counted in *overflow.
HeapEvPlan heapTrapOnEvent(uint8_t ev, bool haveBuffers, bool snapSlotFree, bool endSlotFree,
                           uint8_t snapsThisEpisode, uint32_t* overflow);

// --------------------------------------------------------- free history
struct HeapHist {
  uint32_t fine[AR_HEAPTRAP_HIST_FINE];      // ring of raw samples
  uint32_t coarse[AR_HEAPTRAP_HIST_COARSE];  // ring of per-bucket minimums
  uint32_t n;            // samples pushed
  uint32_t nc;           // coarse buckets completed
  uint32_t bucketMin;
  uint32_t bucketN;
};
void heapHistInit(HeapHist* h);
void heapHistPush(HeapHist* h, uint32_t freeBytes);
// The newest samples summarised, oldest first: up to HIST_SHOW values each
// the lowest of 8 fine samples (the last 128 ms), and up to HIST_SHOW each
// the lowest of 4 coarse buckets (the last 2,048 ms). Only whole groups.
void heapHistSummary(const HeapHist* h, uint32_t* fine, uint8_t* fineN, uint32_t* coarse,
                     uint8_t* coarseN);

// ------------------------------------------------------------ event log
enum HeapEvKind : uint8_t {
  HEK_FEEDER = 0, HEK_ROUTE, HEK_WX, HEK_ISS, HEK_LOGO, HEK_MAP,   // the HT_BUSY_* bits, in order
  HEK_TLS,         // TLS slot granted / released (who = the holder)
  HEK_WEB,         // a web handler began / ended (arg = the WebRoute id)
};
struct HeapEvRec {
  uint32_t ms;
  uint8_t  kind;      // HeapEvKind
  uint8_t  on;        // 1 start / grant / begin, 0 end / release
  int8_t   arg;       // HEK_WEB: the route id
  char     who[AR_HEAPTRAP_NAME_LEN];   // HEK_TLS: the holder's name
};
struct HeapEvLog {
  HeapEvRec rec[AR_HEAPTRAP_EVENTS];
  uint32_t  n;                    // records written (the ring keeps the newest)
  uint16_t  lastBusy;
  const void* lastHolder;
  char      lastHolderName[AR_HEAPTRAP_NAME_LEN];
  int8_t    lastRoute;
};
void heapEvLogInit(HeapEvLog* l);
// One sample: a record per bit, holder or route that changed since the last.
// holderName names holderNow (read only when the holder changed).
void heapEvLogStep(HeapEvLog* l, uint32_t nowMs, uint16_t busy, const void* holderNow,
                   const char* holderName, int8_t route);
// The newest records, oldest first, at most max. Returns how many.
unsigned heapEvLogCopy(const HeapEvLog* l, HeapEvRec* out, unsigned max);

// ------------------------------------------------- per-TLS-session low
enum HeapTlsEvent : uint8_t { HTE_NONE = 0, HTE_GRANT, HTE_RELEASE };
struct HeapTlsWatch {
  uint32_t floor;           // a session whose low is under this is reported
  const void* holder;
  char     name[AR_HEAPTRAP_NAME_LEN];
  uint32_t grantMs;
  uint32_t low;             // lowest free seen in the current session
  // The session that just ended (valid after HTE_RELEASE).
  char     endName[AR_HEAPTRAP_NAME_LEN];
  uint32_t endLow, endDurMs;
  // Read by /metrics; written here only (rule 18).
  uint32_t sessions;        // sessions ended
  uint32_t lowestSession;   // airradar_tls_session_low_bytes, 0 before the first
  uint32_t lowSessions;     // airradar_tls_low_sessions_total: endLow < floor
};
void heapTlsWatchInit(HeapTlsWatch* w, uint32_t floor);
// One sample. A holder that changes straight to another is a RELEASE (the
// next sample's GRANT follows). Returns HTE_RELEASE when a session ended.
HeapTlsEvent heapTlsWatchStep(HeapTlsWatch* w, const void* holderNow, const char* holderName,
                              uint32_t freeBytes, uint32_t nowMs);

// ------------------------------------------- the allocator's minimum
struct HeapMinCap {
  uint32_t step;
  uint32_t lastCap;         // the minimum at the last capture, UINT32_MAX none
};
void heapMinCapInit(HeapMinCap* c, uint32_t step);
// A new "[heap] new min" fired at minNow: ask the sampler for a capture? Not
// while a dip episode is open (it captures itself), not while the slot is
// busy, and only step under the last minimum captured.
// `dipSeen`: heapDipSeenPass()'s answer for this pass.
bool heapMinCaptureWanted(HeapMinCap* c, uint32_t minNow, bool dipSeen, bool slotFree);

struct HeapUnseen {
  uint32_t lastEpisodes;    // dip episodes at the previous loop pass
  uint32_t count;           // airradar_heap_unseen_lows_total (rule 18: here only)
};
// Every loop pass, before the new-min check: whether the sampler saw a dip
// since the previous pass (an episode began, or one is open).
bool heapDipSeenPass(HeapUnseen* u, uint32_t episodesNow, bool episodeOpen);
// At a new-min line: a low under the dip threshold that the sampler did not
// see in this pass is a dip shorter than its period. Returns whether this
// one was, and counts it.
bool heapMinUnseen(HeapUnseen* u, uint32_t minNow, uint32_t threshold, bool seenThisPass);

// Xtensa return addresses carry the caller's window size in the top two
// bits and point past the call: the PC to give addr2line (as IDF's
// esp_cpu_process_stack_pc does). 0 stays 0.
uint32_t heapTrapPcFixup(uint32_t raw);
