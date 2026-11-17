// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap_ctx.cpp — see heap_trap_ctx.h (rule 44, review round 1).
#include "heap_trap_ctx.h"
#include "heap_trap.h"
#include <string.h>

// ============================================================ print gate

static constexpr uint32_t kWindowMs = 1000;

void heapPrintGateInit(HeapPrintGate* g, uint8_t perPass, uint16_t perSec, uint32_t staleMs,
                       uint32_t backoffMs) {
  memset(g, 0, sizeof *g);
  g->backoffMs = backoffMs;
  g->perPass = perPass ? perPass : 1;      // a zero budget would never print, and never drop
  g->perSec = perSec ? perSec : 1;
  g->staleMs = staleMs;
}

static void rollWindow(HeapPrintGate* g, uint32_t nowMs) {
  if (nowMs - g->winStart >= kWindowMs) {  // unsigned: wrap-safe
    g->winStart = nowMs;
    g->winUsed = 0;
  }
}

void heapPrintPassBegin(HeapPrintGate* g, uint32_t nowMs) {
  g->passUsed = 0;
  g->roomKnown = false;
  rollWindow(g, nowMs);
}

HeapPrintVerdict heapPrintAsk(HeapPrintGate* g, uint32_t nowMs, size_t len, HeapRoomFn probe,
                              void* probeCtx) {
  rollWindow(g, nowMs);
  // The budgets first: a line held back by them is not one the console has
  // refused, so it must not age towards a drop -- nor cost a probe.
  if (g->passUsed >= g->perPass || g->winUsed >= g->perSec) return HPV_WAIT;
  if (!g->roomKnown) {
    // Signed: a pass clock read before the probe returned is still resting.
    if (g->backingOff && (int32_t)(nowMs - g->noRoomAt) < (int32_t)g->restMs) {
      g->room = 0;                        // resting: as the console said last time
    } else {
      g->backingOff = false;
      uint32_t done = nowMs;
      g->room = probe ? probe(probeCtx, &done) : -1;
      if (g->room >= 0 && (size_t)g->room < len) {
        const uint32_t took = (int32_t)(done - nowMs) > 0 ? done - nowMs : 0;
        g->backingOff = true;
        g->noRoomAt = done;
        g->restMs = took > g->backoffMs / 2 ? 2 * took : g->backoffMs;
      }
    }
    g->roomKnown = true;
  }
  const int32_t room = g->room;
  if (room >= 0 && (size_t)room < len) {
    if (!g->waiting) {
      g->waiting = true;
      g->waitSince = nowMs;
    }
    if (nowMs - g->waitSince < g->staleMs) return HPV_WAIT;
    g->waiting = false;
    g->dropped++;
    return HPV_DROP;
  }
  g->waiting = false;
  g->backingOff = false;                  // the console took a line: it is draining
  g->passUsed++;
  g->winUsed++;
  if (room >= 0) {                       // what this pass has left, header and alignment too
    const int32_t charge = (int32_t)(((len + 3u) & ~(size_t)3u) + kHeapRingItemHeader);
    g->room = room > charge ? room - charge : 0;
  }
  return HPV_WRITE;
}

// ================================================ episode event -> plan

HeapEvPlan heapTrapOnEvent(uint8_t ev, bool haveBuffers, bool snapSlotFree, bool endSlotFree,
                           uint8_t snapsThisEpisode, uint32_t* overflow) {
  HeapEvPlan p{false, false};
  switch (ev) {
    case HDE_ENTER:
    case HDE_DEEPER:
      // Busy slot: not a loss yet, the dip machine keeps asking (heapDipStep
      // returns DEEPER while no capture has been taken).
      p.capture = haveBuffers && heapTrapSlotOffer(snapSlotFree, false, overflow);
      break;
    case HDE_RECOVER:
      // An episode that ended with no capture lost it -- unless there were no
      // buffers, which the boot line already reported.
      heapTrapSlotOffer(!haveBuffers || snapsThisEpisode > 0, true, overflow);
      p.endRecord = heapTrapSlotOffer(endSlotFree, true, overflow);
      break;
    default:
      break;
  }
  return p;
}

// ========================================================= free history

static constexpr unsigned kFineGroup = AR_HEAPTRAP_HIST_FINE / AR_HEAPTRAP_HIST_SHOW;      // 8
static constexpr unsigned kCoarseGroup = AR_HEAPTRAP_HIST_COARSE / AR_HEAPTRAP_HIST_SHOW;  // 4
static_assert(kFineGroup * AR_HEAPTRAP_HIST_SHOW == AR_HEAPTRAP_HIST_FINE &&
                  kCoarseGroup * AR_HEAPTRAP_HIST_SHOW == AR_HEAPTRAP_HIST_COARSE,
              "the history summarises into HIST_SHOW whole groups");

void heapHistInit(HeapHist* h) {
  memset(h, 0, sizeof *h);
  h->bucketMin = UINT32_MAX;
}

void heapHistPush(HeapHist* h, uint32_t freeBytes, uint32_t nowMs) {
  h->fine[h->n % AR_HEAPTRAP_HIST_FINE] = freeBytes;
  h->fineMs[h->n % AR_HEAPTRAP_HIST_FINE] = nowMs;
  h->n++;
  if (h->bucketN == 0) h->bucketFirstMs = nowMs;
  if (freeBytes < h->bucketMin) h->bucketMin = freeBytes;
  if (++h->bucketN >= AR_HEAPTRAP_HIST_COARSE_STEP) {
    h->coarse[h->nc % AR_HEAPTRAP_HIST_COARSE] = h->bucketMin;
    h->coarseFirstMs[h->nc % AR_HEAPTRAP_HIST_COARSE] = h->bucketFirstMs;
    h->coarseLastMs[h->nc % AR_HEAPTRAP_HIST_COARSE] = nowMs;
    h->nc++;
    h->bucketN = 0;
    h->bucketMin = UINT32_MAX;
  }
}

// The newest `avail` entries of a ring of `size`, as `groups` minimums of
// `group` entries each, oldest first. *firstIdx / *lastIdx: the ring
// positions of the oldest and newest entry used (when groups > 0).
static uint8_t summarise(const uint32_t* ring, uint32_t size, uint32_t written, unsigned group,
                         uint32_t* out, uint32_t* firstIdx, uint32_t* lastIdx) {
  const uint32_t avail = written < size ? written : size;
  const unsigned groups = (unsigned)(avail / group);
  const uint32_t first = written - groups * group;      // oldest entry used
  for (unsigned g = 0; g < groups; ++g) {
    uint32_t lo = UINT32_MAX;
    for (unsigned k = 0; k < group; ++k) {
      const uint32_t v = ring[(first + g * group + k) % size];
      if (v < lo) lo = v;
    }
    out[g] = lo;
  }
  *firstIdx = first % size;
  *lastIdx = (written - 1) % size;
  return (uint8_t)groups;
}

void heapHistView(const HeapHist* h, HeapHistView* v) {
  memset(v, 0, sizeof *v);
  uint32_t a, b;
  v->fineN = summarise(h->fine, AR_HEAPTRAP_HIST_FINE, h->n, kFineGroup, v->fine, &a, &b);
  if (v->fineN) v->fineSpanMs = h->fineMs[b] - h->fineMs[a];          // unsigned: wrap-safe
  v->coarseN = summarise(h->coarse, AR_HEAPTRAP_HIST_COARSE, h->nc, kCoarseGroup, v->coarse, &a, &b);
  if (v->coarseN) v->coarseSpanMs = h->coarseLastMs[b] - h->coarseFirstMs[a];
}

// ============================================================ event log

void heapEvLogInit(HeapEvLog* l) {
  memset(l, 0, sizeof *l);
  l->lastRoute = HT_ROUTE_NONE;
}

bool heapEvLastHas(const HeapEvLast* t, unsigned kind, bool on) {
  if (kind >= HEK_N) return false;
  return ((on ? t->onSeen : t->offSeen) >> kind) & 1u;
}

static HeapEvRec* evNext(HeapEvLog* l, uint32_t nowMs, uint8_t kind, bool on) {
  if (kind < HEK_N) {                     // the table first: it is what cannot scroll
    if (on) { l->last.onMs[kind] = nowMs; l->last.onSeen |= (uint8_t)(1u << kind); }
    else    { l->last.offMs[kind] = nowMs; l->last.offSeen |= (uint8_t)(1u << kind); }
  }
  HeapEvRec* r = &l->rec[l->n % AR_HEAPTRAP_EVENTS];
  l->n++;
  memset(r, 0, sizeof *r);
  r->ms = nowMs;
  r->kind = kind;
  r->on = on ? 1 : 0;
  r->arg = HT_ROUTE_NONE;
  return r;
}

void heapEvLogStep(HeapEvLog* l, uint32_t nowMs, uint16_t busy, const void* holderNow,
                   const char* holderName, int8_t route) {
  const uint16_t changed = (uint16_t)(busy ^ l->lastBusy);
  for (uint8_t k = HEK_FEEDER; k <= HEK_MAP; ++k)
    if (changed & (1u << k)) evNext(l, nowMs, k, (busy >> k) & 1u);
  l->lastBusy = busy;
  if (holderNow != l->lastHolder) {
    if (l->lastHolder) {
      HeapEvRec* r = evNext(l, nowMs, HEK_TLS, false);
      memcpy(r->who, l->lastHolderName, sizeof r->who);
    }
    if (holderNow) {
      HeapEvRec* r = evNext(l, nowMs, HEK_TLS, true);
      heapTrapCopyName(r->who, sizeof r->who, holderName);
      memcpy(l->lastHolderName, r->who, sizeof r->who);
    } else {
      l->lastHolderName[0] = '\0';
    }
    l->lastHolder = holderNow;
  }
  if (route != l->lastRoute) {
    if (l->lastRoute != HT_ROUTE_NONE) evNext(l, nowMs, HEK_WEB, false)->arg = l->lastRoute;
    if (route != HT_ROUTE_NONE) evNext(l, nowMs, HEK_WEB, true)->arg = route;
    l->lastRoute = route;
  }
}

unsigned heapEvLogCopy(const HeapEvLog* l, HeapEvRec* out, unsigned max) {
  if (!out) return 0;
  const uint32_t avail = l->n < AR_HEAPTRAP_EVENTS ? l->n : AR_HEAPTRAP_EVENTS;
  const unsigned k = avail < max ? (unsigned)avail : max;
  const uint32_t first = l->n - k;
  for (unsigned i = 0; i < k; ++i) out[i] = l->rec[(first + i) % AR_HEAPTRAP_EVENTS];
  return k;
}

// ================================================ per-TLS-session low

void heapTlsWatchInit(HeapTlsWatch* w, uint32_t floor) {
  memset(w, 0, sizeof *w);
  w->floor = floor;
}

HeapTlsEvent heapTlsWatchStep(HeapTlsWatch* w, const void* holderNow, const char* holderName,
                              uint32_t freeBytes, uint32_t nowMs) {
  if (w->holder && holderNow != w->holder) {
    memcpy(w->endName, w->name, sizeof w->endName);
    w->endLow = w->low;
    w->endDurMs = nowMs - w->grantMs;
    w->sessions++;
    if (w->lowestSession == 0 || w->low < w->lowestSession) w->lowestSession = w->low;
    if (w->low < w->floor) w->lowSessions++;
    w->holder = nullptr;
    return HTE_RELEASE;            // a new holder is granted on the next sample
  }
  if (!w->holder && holderNow) {
    w->holder = holderNow;
    heapTrapCopyName(w->name, sizeof w->name, holderName);
    w->grantMs = nowMs;
    w->low = freeBytes;
    return HTE_GRANT;
  }
  if (w->holder && freeBytes < w->low) w->low = freeBytes;
  return HTE_NONE;
}

// ============================================ the allocator's minimum

void heapMinCapInit(HeapMinCap* c, uint32_t step) {
  c->step = step;
  c->lastCap = UINT32_MAX;
}

bool heapMinCaptureWanted(HeapMinCap* c, uint32_t minNow, bool dipSeen, bool slotFree) {
  if (dipSeen || !slotFree) return false;
  if (c->lastCap != UINT32_MAX && (c->lastCap < c->step || minNow > c->lastCap - c->step))
    return false;
  c->lastCap = minNow;
  return true;
}

bool heapDipSeenPass(HeapUnseen* u, uint32_t episodesNow, bool episodeOpen) {
  const bool seen = episodeOpen || episodesNow != u->lastEpisodes;
  u->lastEpisodes = episodesNow;
  return seen;
}

bool heapMinUnseen(HeapUnseen* u, uint32_t minNow, uint32_t threshold, bool seenThisPass) {
  if (minNow >= threshold || seenThisPass) return false;
  u->count++;
  return true;
}

uint32_t heapTrapPcFixup(uint32_t raw) {
  if (raw & 0x80000000u) raw = (raw & 0x3FFFFFFFu) | 0x40000000u;
  return raw < 3 ? 0 : raw - 3;
}
