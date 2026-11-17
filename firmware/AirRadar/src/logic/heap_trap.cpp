// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// heap_trap.cpp — see heap_trap.h (rule 44).
#include "heap_trap.h"
#include "web_policy.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// ================================================================ dip episode

void heapDipInit(HeapDip* d, uint32_t threshold, uint32_t hysteresis,
                 uint32_t deeperStep, uint8_t maxSnaps) {
  memset(d, 0, sizeof *d);
  d->threshold = threshold;
  d->rearmAt = (threshold > UINT32_MAX - hysteresis) ? UINT32_MAX : threshold + hysteresis;
  d->deeperStep = deeperStep;
  d->maxSnaps = maxSnaps;
}

HeapDipEvent heapDipStep(HeapDip* d, uint32_t freeBytes, uint32_t nowMs) {
  if (!d->below) {
    if (freeBytes >= d->threshold) return HDE_NONE;
    d->below = true;
    d->startMs = nowMs;
    d->samples = 1;
    d->snaps = 0;
    d->snapFree = 0;
    d->episodes++;
    d->lastLow = freeBytes;
    return HDE_ENTER;
  }
  d->samples++;
  if (freeBytes >= d->rearmAt) {
    d->below = false;
    d->lastDurMs = nowMs - d->startMs;     // unsigned: wrap-safe
    d->lastSamples = d->samples;
    return HDE_RECOVER;
  }
  if (freeBytes < d->lastLow) d->lastLow = freeBytes;
  if (d->snaps >= d->maxSnaps || freeBytes >= d->threshold) return HDE_NONE;
  // No capture yet (the edge's slot was busy): ask again at once.
  if (d->snaps == 0) return HDE_DEEPER;
  if (d->snapFree >= d->deeperStep && freeBytes <= d->snapFree - d->deeperStep) return HDE_DEEPER;
  return HDE_NONE;
}

void heapDipSnapTaken(HeapDip* d, uint32_t freeBytes) {
  if (d->snaps < 0xFF) d->snaps++;
  d->snapFree = freeBytes;
}

bool heapTrapSlotOffer(bool slotFree, bool mustKeep, uint32_t* overflow) {
  if (slotFree) return true;
  if (mustKeep && overflow) (*overflow)++;
  return false;
}

// ====================================================== failed allocations
// heapFailPush and heapTrapCopyName run inside the alloc-failed hook: in
// IRAM on the device, touching nothing but their arguments, with no call
// out (not even memcpy) so nothing they need can be in flash.

void heapFailRingInit(HeapFailRing* r) { memset(r, 0, sizeof *r); }

// No string literal anywhere on this path: a literal is flash rodata, and an
// ISR record is written with the cache possibly off. The placeholders are
// stored byte by byte as immediates instead (checked on the ELF by
// tests/release/heaptrap-iram.sh).
static HEAP_TRAP_IRAM void putPlaceholder(char* dst, size_t cap, char a, char b, char c) {
  size_t i = 0;
  if (i + 1 < cap && a) dst[i++] = a;
  if (i + 1 < cap && b) dst[i++] = b;
  if (i + 1 < cap && c) dst[i++] = c;
  dst[i] = '\0';
}

HEAP_TRAP_IRAM void heapTrapCopyName(char* dst, size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  if (!src) { putPlaceholder(dst, cap, '?', 0, 0); return; }
  size_t i = 0;
  for (; i + 1 < cap && src[i]; ++i) {
    const unsigned char c = (unsigned char)src[i];
    dst[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
  }
  dst[i] = '\0';
}

HEAP_TRAP_IRAM bool heapFailPush(HeapFailRing* r, uint32_t ms, uint32_t size, uint32_t caps,
                                 uint32_t freeInt, uint32_t largestInt, const char* func,
                                 const char* task, bool isr) {
  r->total++;
  r->lastSize = size;
  if (r->head - r->tail >= AR_HEAPTRAP_RING) {   // full: keep the first, count the rest
    r->overflow++;
    return false;
  }
  HeapFailRec* e = &r->rec[r->head & (AR_HEAPTRAP_RING - 1)];
  e->ms = ms;
  e->size = size;
  e->caps = caps;
  e->isr = isr ? 1 : 0;
  e->freeInt = isr ? 0 : freeInt;
  e->largestInt = isr ? 0 : largestInt;
  e->func = func;
  if (isr) putPlaceholder(e->task, sizeof e->task, 'i', 's', 'r');
  else heapTrapCopyName(e->task, sizeof e->task, task);
  r->head++;                                     // published last
  return true;
}

bool heapFailPop(HeapFailRing* r, HeapFailRec* out) {
  if (r->tail == r->head) return false;
  *out = r->rec[r->tail & (AR_HEAPTRAP_RING - 1)];
  r->tail++;
  return true;
}

// ================================================================= new min

void heapMinLogInit(HeapMinLog* m, uint32_t floor) {
  m->floor = floor;
  m->lastLogged = UINT32_MAX;
}

bool heapMinLogStep(HeapMinLog* m, uint32_t minNow) {
  if (minNow >= m->floor || minNow >= m->lastLogged) return false;
  m->lastLogged = minNow;
  return true;
}

// ================================================================= names

const char* heapTrapRoutePath(int route) {
  switch (route) {
    case HT_ROUTE_NONE:      return "(request)";
    case WR_ROOT:            return "/";
    case WR_SAVE:            return "/save";
    case WR_WIFI:            return "/wifi";
    case WR_NET:             return "/net";
    case WR_FORGET:          return "/forget";
    case WR_INTEGRATIONS:    return "/integrations";
    case WR_UPDATE:          return "/update";
    case WR_API_STATE:       return "/api/state";
    case WR_API_CONFIG_GET:  return "/api/config";
    case WR_API_CONFIG_POST: return "/api/config";
    case WR_API_SELECT:      return "/api/select";
    case WR_API_PROBE:       return "/api/probe";
    case WR_SCREEN:          return "/screen.bmp";
    case WR_METRICS:         return "/metrics";
    case WR_STALLS:          return "/api/stalls";
    // Not the path: a release ELF must not hold the literal "/api/heapwalk"
    // (tests/release/no-diag-endpoints.sh), and this table is in every build.
    case WR_HEAPWALK:        return "(diag heap walk)";
    case WR_NOT_FOUND:       return "(not found)";
    default:                 return "(unknown)";
  }
}

// core/stall.h StallStage order. core/stall.cpp prints the same names.
static const char* const kStageNames[] = {
    "lvgl", "web", "feeder", "enrich", "map", "mqtt", "logos", "tracks", "uitick", "deadreck",
};

const char* heapTrapStageName(uint8_t stage) {
  if (stage == HT_STAGE_NONE) return "loop";
  if (stage < sizeof kStageNames / sizeof kStageNames[0]) return kStageNames[stage];
  return "other";
}

static bool pathChar(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '/' || c == '.' || c == '_' || c == '-' || c == '(' || c == ')';
}

size_t heapTrapPathCopy(char* dst, size_t cap, const char* path) {
  if (!dst || cap == 0) return 0;
  size_t n = 0;
  if (path) {
    for (; n + 1 < cap && path[n] && path[n] != '?' && path[n] != '#'; ++n)
      dst[n] = pathChar((unsigned char)path[n]) ? path[n] : '_';
  }
  dst[n] = '\0';
  return n;
}

// ================================================================== text

namespace {
// An appender over a fixed buffer: always NUL-terminated, never past cap.
struct Out {
  char* b;
  size_t cap, n;
  void add(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
  void name(const char* s, size_t max);    // a fixed-width field, maybe unterminated
  void path(const char* p);
  size_t done() const { return n; }
};

void Out::add(const char* fmt, ...) {
  if (!b || n + 1 >= cap) return;
  va_list ap;
  va_start(ap, fmt);
  const int w = vsnprintf(b + n, cap - n, fmt, ap);
  va_end(ap);
  if (w < 0) { b[n] = '\0'; return; }
  n += ((size_t)w < cap - n) ? (size_t)w : cap - n - 1;
}

// Reads at most max bytes of s (a fixed field need not be terminated), and
// at most kNameMax: task names are 15, the heap's function names under 32.
void Out::name(const char* s, size_t max) {
  constexpr size_t kNameMax = 32;
  char tmp[kNameMax + 1];
  size_t i = 0;
  for (; i < max && i < kNameMax && s[i]; ++i) tmp[i] = s[i];
  tmp[i] = '\0';
  char clean[kNameMax + 1];
  heapTrapCopyName(clean, sizeof clean, tmp);
  add("%s", clean);
}

void Out::path(const char* p) {
  char tmp[48];
  heapTrapPathCopy(tmp, sizeof tmp, p);
  add("%s", tmp);
}

Out start(char* buf, size_t cap) {
  Out o{buf, buf ? cap : 0, 0};
  if (buf && cap) buf[0] = '\0';
  return o;
}

void addBusy(Out& o, uint16_t busy) {
  static const struct { uint16_t bit; const char* name; } kBits[] = {
      {HT_BUSY_FEEDER, "feeder"}, {HT_BUSY_ROUTE, "route"}, {HT_BUSY_WX, "wx"},
      {HT_BUSY_ISS, "iss"},       {HT_BUSY_LOGO, "logo"},   {HT_BUSY_MAP, "map"},
  };
  o.add("busy");
  bool any = false;
  for (const auto& k : kBits)
    if (busy & k.bit) { o.add(" %s", k.name); any = true; }
  if (!any) o.add(" none");
}

char stateLetter(uint8_t st) {
  // eTaskState: eRunning, eReady, eBlocked, eSuspended, eDeleted (vTaskList's letters).
  static const char kLetters[] = {'X', 'R', 'B', 'S', 'D'};
  return st < sizeof kLetters ? kLetters[st] : '?';
}
}  // namespace

size_t heapTrapFormatFail(char* buf, size_t cap, const HeapFailRec* r) {
  Out o = start(buf, cap);
  if (!r) return 0;
  o.add("[heap] alloc failed: %lu B caps 0x%lx in ", (unsigned long)r->size, (unsigned long)r->caps);
  o.name(r->task, sizeof r->task - 1);
  o.add(" at %lu ms, ", (unsigned long)r->ms);
  if (r->isr) {
    o.add("free not read in an ISR");
  } else {
    o.add("free %lu largest %lu", (unsigned long)r->freeInt, (unsigned long)r->largestInt);
  }
  if (r->func) {
    o.add(" (");
    o.name(r->func, 32);
    o.add(")");
  }
  o.add("\n");
  return o.done();
}

size_t heapTrapFormatLost(char* buf, size_t cap, uint32_t lost) {
  Out o = start(buf, cap);
  o.add("[heap] %lu alloc failure record(s) lost: ring full\n", (unsigned long)lost);
  return o.done();
}

size_t heapTrapFormatSnapLine(char* buf, size_t cap, const HeapSnap* s, unsigned i) {
  Out o = start(buf, cap);
  if (!s) return 0;
  const unsigned shown = s->taskShown < AR_HEAPTRAP_MAX_TASKS ? s->taskShown : AR_HEAPTRAP_MAX_TASKS;
  if (i >= 3 + shown) return 0;
  o.add("[heap] dip #%lu.%u", (unsigned long)s->episode, (unsigned)s->index);
  if (i == 0) {
    o.add(" at %lu ms: free %lu largest %lu min %lu psram %lu\n", (unsigned long)s->ms,
          (unsigned long)s->freeInt, (unsigned long)s->largestInt, (unsigned long)s->minInt,
          (unsigned long)s->freePsram);
  } else if (i == 1) {
    o.add(" ");
    addBusy(o, s->busy);
    o.add("; tls ");
    if (s->tlsHolder == HT_TLS_FREE) o.add("free");
    else if (s->tlsHolder >= 0 && (unsigned)s->tlsHolder < shown)
      o.name(s->tasks[s->tlsHolder].name, sizeof s->tasks[0].name - 1);
    else o.add("(exited task)");
    o.add("; yield %u; tls_conn %lu; sockets ", (unsigned)(s->tlsYield ? 1 : 0),
          (unsigned long)s->tlsConn);
    if (s->sockets < 0) o.add("n/a");
    else o.add("%d/%u", (int)s->sockets, (unsigned)s->socketsMax);
    o.add("; loop %s", heapTrapStageName(s->loopStage));
    if (s->loopStage == 1) {                     // ST_WEB: which route, by path only
      o.add(" ");
      o.path(heapTrapRoutePath(s->webRoute));
    }
    o.add("\n");
  } else if (i == 2) {
    if (s->taskShown == 0)
      o.add(" tasks %u, more than %u: not listed\n", (unsigned)s->taskCount,
            (unsigned)AR_HEAPTRAP_MAX_TASKS);
    else
      o.add(" tasks %u, listed %u\n", (unsigned)s->taskCount, shown);
  } else {
    const HeapTaskRec& t = s->tasks[i - 3];
    o.add(" task ");
    o.name(t.name, sizeof t.name - 1);
    o.add(" %c p%u c", stateLetter(t.state), (unsigned)t.prio);
    if (t.core < 0) o.add("-");
    else o.add("%d", (int)t.core);
    o.add(" hwm %lu", (unsigned long)t.hwm);
    if (t.extStack) o.add(" psram-stack");
    if (s->tlsHolder == (int)(i - 3)) o.add(" tls");
    o.add("\n");
  }
  return o.done();
}

size_t heapTrapFormatRecover(char* buf, size_t cap, uint32_t episode, uint32_t durMs,
                             uint32_t samples, uint32_t low, uint32_t minNow) {
  Out o = start(buf, cap);
  o.add("[heap] dip #%lu over after %lu ms, %lu samples: lowest %lu, heap_min %lu\n",
        (unsigned long)episode, (unsigned long)durMs, (unsigned long)samples,
        (unsigned long)low, (unsigned long)minNow);
  return o.done();
}

size_t heapTrapFormatNewMin(char* buf, size_t cap, uint32_t minNow, uint32_t freeNow,
                            uint32_t largestNow, uint16_t busy, const char* tlsHolder,
                            const char* webPath) {
  Out o = start(buf, cap);
  o.add("[heap] new min %lu (free %lu, largest %lu); ", (unsigned long)minNow,
        (unsigned long)freeNow, (unsigned long)largestNow);
  addBusy(o, busy);
  o.add("; tls ");
  if (tlsHolder) o.name(tlsHolder, AR_HEAPTRAP_NAME_LEN - 1);
  else o.add("free");
  if (webPath) {
    o.add("; set in web ");
    o.path(webPath);
  }
  o.add("\n");
  return o.done();
}

size_t heapTrapFormatArmed(char* buf, size_t cap, bool snapshotBuffers) {
  Out o = start(buf, cap);
  o.add("[heap] trap armed: dip below %lu B, re-arm at %lu, sampler %u ms on core %u prio %u, "
        "ring %u, tasks %u\n",
        (unsigned long)AR_HEAPTRAP_DIP_BYTES,
        (unsigned long)(AR_HEAPTRAP_DIP_BYTES + AR_HEAPTRAP_HYST_BYTES),
        (unsigned)AR_HEAPTRAP_PERIOD_MS, (unsigned)AR_HEAPTRAP_CORE, (unsigned)AR_HEAPTRAP_PRIO,
        (unsigned)AR_HEAPTRAP_RING, (unsigned)AR_HEAPTRAP_MAX_TASKS);
  if (!snapshotBuffers)
    o.add("[heap] trap: no PSRAM for the snapshot - dips are counted, not captured\n");
  return o.done();
}
