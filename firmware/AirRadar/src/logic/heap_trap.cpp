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
  d->lowestEver = UINT32_MAX;
}

HeapDipEvent heapDipStep(HeapDip* d, uint32_t freeBytes, uint32_t nowMs) {
  if (freeBytes < d->lowestEver) d->lowestEver = freeBytes;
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

uint32_t heapDipDeeperMissed(const HeapDip* d) {
  // heapDipStep asks for a deeper capture while free <= snapFree - step, so
  // each further step under the last capture is one it would have taken.
  if (!d || d->snaps == 0 || d->snaps >= d->maxSnaps || d->deeperStep == 0) return 0;
  if (d->lastLow > d->snapFree) return 0;
  const uint32_t levels = (d->snapFree - d->lastLow) / d->deeperStep;
  const uint32_t left = (uint32_t)(d->maxSnaps - d->snaps);
  return levels < left ? levels : left;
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

HEAP_TRAP_IRAM uint8_t heapTrapHowForStack(uint32_t sp, uint32_t stackStart, uint32_t readMargin,
                                           uint32_t unwindMargin) {
  if (stackStart == 0 || sp < stackStart) return HFH_STACK_LOW;
  const uint32_t room = sp - stackStart;
  if (room >= unwindMargin && room >= readMargin) return HFH_READ;
  return room >= readMargin ? HFH_READ_SHALLOW : HFH_STACK_LOW;
}

HEAP_TRAP_IRAM bool heapFailRingFull(const HeapFailRing* r) {
  return r->head - r->tail >= AR_HEAPTRAP_RING;
}

HEAP_TRAP_IRAM bool heapFailPush(HeapFailRing* r, uint32_t ms, uint32_t size, uint32_t caps,
                                 uint32_t freeInt, uint8_t how, const char* func,
                                 const char* task, const uint32_t* pcs, unsigned npcs) {
  r->total++;
  r->lastSize = size;
  if (heapFailRingFull(r)) {                     // full: keep the first, count the rest
    r->overflow++;
    return false;
  }
  if (how > HFH_STACK_LOW) how = HFH_CACHE_OFF;      // unknown: claim nothing was read
  HeapFailRec* e = &r->rec[r->head & (AR_HEAPTRAP_RING - 1)];
  e->ms = ms;
  e->size = size;
  e->caps = caps;
  e->how = how;
  e->freeInt = (how == HFH_READ || how == HFH_READ_SHALLOW) ? freeInt : 0;
  if (how == HFH_READ_SHALLOW || how == HFH_STACK_LOW) npcs = 0;   // no unwind was done
  e->func = func;
  if (how == HFH_ISR) putPlaceholder(e->task, sizeof e->task, 'i', 's', 'r');
  else heapTrapCopyName(e->task, sizeof e->task, task);
  for (unsigned i = 0; i < AR_HEAPTRAP_PCS; ++i) e->pcs[i] = (pcs && i < npcs) ? pcs[i] : 0;
  r->head++;                                     // published last
  return true;
}

bool heapFailPeek(const HeapFailRing* r, HeapFailRec* out) {
  if (r->tail == r->head) return false;
  *out = r->rec[r->tail & (AR_HEAPTRAP_RING - 1)];
  return true;
}

void heapFailDrop(HeapFailRing* r) {
  if (r->tail != r->head) r->tail++;
}

bool heapFailPop(HeapFailRing* r, HeapFailRec* out) {
  if (!heapFailPeek(r, out)) return false;
  heapFailDrop(r);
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
  switch (r->how) {
    case HFH_READ:
    case HFH_READ_SHALLOW: o.add("free %lu", (unsigned long)r->freeInt); break;
    case HFH_ISR:       o.add("free not read in an ISR"); break;
    case HFH_BUSY:      o.add("free not read (ring full)"); break;
    case HFH_STACK_LOW: o.add("free not read: stack low"); break;
    default:            o.add("free not read with the cache off"); break;
  }
  if (r->func) {
    o.add(" (");
    o.name(r->func, 32);
    o.add(")");
  }
  if (r->how == HFH_READ_SHALLOW) o.add("; callers not read: stack low");
  bool any = false;
  for (unsigned i = 0; i < AR_HEAPTRAP_PCS; ++i) {
    if (!r->pcs[i]) continue;
    o.add(any ? " 0x%08lx" : " from 0x%08lx", (unsigned long)heapTrapPcFixup(r->pcs[i]));
    any = true;
  }
  o.add("\n");
  return o.done();
}

size_t heapTrapFormatLost(char* buf, size_t cap, uint32_t lost) {
  Out o = start(buf, cap);
  o.add("[heap] %lu alloc failure record(s) lost: ring full\n", (unsigned long)lost);
  return o.done();
}

namespace {
const char* evName(uint8_t kind) {
  static const char* const kNames[] = {"feeder", "route", "wx", "iss", "logo", "map"};
  return kind < sizeof kNames / sizeof kNames[0] ? kNames[kind] : "?";
}

void addTls(Out& o, const HeapSnap* s, unsigned shown) {
  o.add("tls ");
  if (s->tlsHolder == HT_TLS_FREE) { o.add("free"); return; }
  const bool listed = s->tlsHolder >= 0 && (unsigned)s->tlsHolder < shown;
  if (s->tlsName[0]) {
    o.name(s->tlsName, sizeof s->tlsName - 1);
    if (s->walked && !listed) o.add(" (not in the task list)");
  } else if (listed) {
    o.name(s->tasks[s->tlsHolder].name, sizeof s->tasks[0].name - 1);
  } else {
    o.add("(exited task)");
  }
  o.add(" held %lu ms", (unsigned long)s->tlsAgeMs);
}

void addHist(Out& o, unsigned samples, const uint32_t* v, uint8_t n, uint32_t spanMs) {
  const unsigned k = n < AR_HEAPTRAP_HIST_SHOW ? n : AR_HEAPTRAP_HIST_SHOW;
  if (k) o.add(" free by %u samples over %lu ms, oldest first:", samples, (unsigned long)spanMs);
  else o.add(" free by %u samples, oldest first:", samples);
  if (!k) o.add(" none");
  for (unsigned i = 0; i < k; ++i) o.add(" %lu", (unsigned long)v[i]);
  o.add("\n");
}

void addFineHist(Out& o, const HeapHistView& h) {
  addHist(o, AR_HEAPTRAP_HIST_FINE / AR_HEAPTRAP_HIST_SHOW, h.fine, h.fineN, h.fineSpanMs);
}
void addCoarseHist(Out& o, const HeapHistView& h) {
  addHist(o, AR_HEAPTRAP_HIST_COARSE / AR_HEAPTRAP_HIST_SHOW * AR_HEAPTRAP_HIST_COARSE_STEP,
          h.coarse, h.coarseN, h.coarseSpanMs);
}

void addAgo(Out& o, const HeapEvLast& t, unsigned k, bool on, uint32_t atMs) {
  if (!heapEvLastHas(&t, k, on)) { o.add("-"); return; }
  const uint32_t ms = on ? t.onMs[k] : t.offMs[k];
  if (ms <= atMs) o.add("%lu", (unsigned long)(atMs - ms));
  else o.add("+%lu", (unsigned long)(ms - atMs));
}

void addLast(Out& o, const HeapSnap* s) {
  o.add(" last start/end, ms before:");
  for (unsigned k = 0; k < HEK_N; ++k) {
    o.add(" %s ", k == HEK_TLS ? "tls" : k == HEK_WEB ? "web" : evName((uint8_t)k));
    addAgo(o, s->last, k, true, s->ms);
    o.add("/");
    addAgo(o, s->last, k, false, s->ms);
  }
  o.add("\n");
}

void addEvent(Out& o, const HeapSnap* s, const HeapEvRec& e) {
  if (e.ms <= s->ms) o.add(" event -%lu ms ", (unsigned long)(s->ms - e.ms));
  else o.add(" event +%lu ms ", (unsigned long)(e.ms - s->ms));
  if (e.kind == HEK_TLS) {
    o.add(e.on ? "tls grant " : "tls release ");
    if (e.who[0]) o.name(e.who, sizeof e.who - 1);
    else o.add("?");
  } else if (e.kind == HEK_WEB) {
    o.add("web ");
    o.path(heapTrapRoutePath(e.arg));
    if (!e.on) o.add(" done");
  } else {
    o.add("%s %s", evName(e.kind), e.on ? "start" : "end");
  }
  o.add("\n");
}
}  // namespace

size_t heapTrapFormatSnapLine(char* buf, size_t cap, const HeapSnap* s, unsigned i) {
  Out o = start(buf, cap);
  if (!s) return 0;
  const unsigned shown = !s->walked ? 0
                         : (s->taskShown < AR_HEAPTRAP_MAX_TASKS ? s->taskShown
                                                                 : AR_HEAPTRAP_MAX_TASKS);
  const unsigned evN = s->evN < AR_HEAPTRAP_SNAP_EVENTS ? s->evN : AR_HEAPTRAP_SNAP_EVENTS;
  const unsigned kEvents = 6, kTaskCount = kEvents + evN, kTasks = kTaskCount + 1;
  if (i >= kTasks + shown) return 0;
  if (s->kind == HSK_MIN) o.add("[heap] min #%lu", (unsigned long)s->episode);
  else o.add("[heap] dip #%lu.%u", (unsigned long)s->episode, (unsigned)s->index);
  if (i == 0) {
    o.add(" at %lu ms: free %lu largest ", (unsigned long)s->ms, (unsigned long)s->freeInt);
    if (s->infoRead) o.add("%lu", (unsigned long)s->largestInt);
    else o.add("n/a");
    o.add(" min %lu psram %lu; sampler low %lu; capture %lu us, walk %lu us\n",
          (unsigned long)s->minInt, (unsigned long)s->freePsram, (unsigned long)s->samplerLow,
          (unsigned long)s->captureUs, (unsigned long)s->walkUs);
  } else if (i == 1) {
    if (s->infoRead)
      o.add(" blocks %lu used (%lu B), %lu free\n", (unsigned long)s->allocBlocks,
            (unsigned long)s->allocBytes, (unsigned long)s->freeBlocks);
    else
      o.add(" blocks not read: a deeper capture\n");
  } else if (i == 2) {
    o.add(" ");
    addBusy(o, s->busy);
    o.add("; ");
    addTls(o, s, shown);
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
  } else if (i == 3) {
    addFineHist(o, s->hist);
  } else if (i == 4) {
    addCoarseHist(o, s->hist);
  } else if (i == 5) {
    addLast(o, s);
  } else if (i < kTaskCount) {
    addEvent(o, s, s->ev[i - kEvents]);
  } else if (i == kTaskCount) {
    if (!s->walked)
      o.add(" tasks not walked: a deeper capture, see its events\n");
    else if (s->taskShown == 0)
      o.add(" tasks %u, more than %u: not listed\n", (unsigned)s->taskCount,
            (unsigned)AR_HEAPTRAP_MAX_TASKS);
    else
      o.add(" tasks %u, listed %u\n", (unsigned)s->taskCount, shown);
  } else {
    const unsigned t = i - kTasks;
    const HeapTaskRec& r = s->tasks[t];
    o.add(" task ");
    o.name(r.name, sizeof r.name - 1);
    o.add(" %c p%u c", stateLetter(r.state), (unsigned)r.prio);
    if (r.core < 0) o.add("-");
    else o.add("%d", (int)r.core);
    o.add(" hwm %lu", (unsigned long)r.hwm);
    if (r.extStack) o.add(" psram-stack");
    if (s->tlsHolder == (int)t) o.add(" tls");
    o.add("\n");
  }
  return o.done();
}

size_t heapTrapFormatEndLine(char* buf, size_t cap, const HeapEndRec* e, const HeapHistView* hist,
                             uint32_t minNow, unsigned i) {
  Out o = start(buf, cap);
  if (!e || i > (hist ? 2u : 0u)) return 0;
  o.add("[heap] dip #%lu over", (unsigned long)e->episode);
  if (i == 0) {
    o.add(" after %lu ms, %lu samples: lowest %lu, heap_min %lu", (unsigned long)e->durMs,
          (unsigned long)e->samples, (unsigned long)e->low, (unsigned long)minNow);
    if (e->deeperMissed)
      o.add("; %lu deeper capture%s skipped", (unsigned long)e->deeperMissed,
            e->deeperMissed == 1 ? "" : "s");
    o.add("\n");
  } else if (i == 1)
    addFineHist(o, *hist);
  else
    addCoarseHist(o, *hist);
  return o.done();
}

void heapMinLineMerge(HeapMinLine* pending, bool waiting, const HeapMinLine* fresh) {
  if (!waiting) { *pending = *fresh; return; }
  const bool captured = pending->captured, unseen = pending->unseen;
  const uint32_t serial = pending->serial;
  *pending = *fresh;
  // No second heap walk for the largest block, and the one read earlier is
  // from another moment than this minimum: printed n/a (code R3-L4).
  pending->largestNow = 0;
  pending->largestRead = false;
  pending->unseen = unseen || fresh->unseen;
  if (!fresh->captured && captured) {
    pending->captured = true;
    pending->serial = serial;
  }
}

size_t heapTrapFormatNewMin(char* buf, size_t cap, const HeapMinLine* m) {
  Out o = start(buf, cap);
  if (!m) return 0;
  o.add("[heap] new min %lu (free %lu, largest ", (unsigned long)m->minNow,
        (unsigned long)m->freeNow);
  if (m->largestRead) o.add("%lu); ", (unsigned long)m->largestNow);
  else o.add("n/a); ");
  addBusy(o, m->busy);
  o.add("; tls ");
  if (m->tlsHolder) {
    o.name(m->tlsHolder, AR_HEAPTRAP_NAME_LEN - 1);
    o.add(" held %lu ms", (unsigned long)m->tlsAgeMs);
  } else {
    o.add("free");
  }
  o.add("; sampler low %lu", (unsigned long)m->samplerLow);
  if (m->unseen) o.add("; shorter than the sampler's period");
  if (m->webPath) {
    o.add("; set in web ");
    o.path(m->webPath);
  }
  if (m->captured) o.add("; capture min #%lu follows", (unsigned long)m->serial);
  o.add("\n");
  return o.done();
}

size_t heapTrapFormatTlsSession(char* buf, size_t cap, const HeapTlsWatch* w) {
  Out o = start(buf, cap);
  if (!w) return 0;
  o.add("[heap] tls session #%lu ", (unsigned long)w->sessions);
  o.name(w->endName, sizeof w->endName - 1);
  o.add(": lowest free %lu in %lu ms\n", (unsigned long)w->endLow, (unsigned long)w->endDurMs);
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

HeapBaselineDue heapBaselineDue(uint32_t nowMs, uint32_t atMs, uint32_t giveUpMs, uint16_t busy,
                                bool tlsHeld) {
  if (nowMs < atMs) return HBD_NOT_YET;
  if (!busy && !tlsHeld) return HBD_IDLE;
  return nowMs - atMs >= giveUpMs ? HBD_GAVE_UP : HBD_NOT_YET;
}

size_t heapTrapFormatBaseline(char* buf, size_t cap, const HeapBaseline* b) {
  Out o = start(buf, cap);
  if (!b) return 0;
  o.add("[heap] baseline at %lu ms: free %lu largest %lu; blocks %lu used (%lu B), %lu free; ",
        (unsigned long)b->ms, (unsigned long)b->freeInt, (unsigned long)b->largest,
        (unsigned long)b->allocBlocks, (unsigned long)b->allocBytes,
        (unsigned long)b->freeBlocks);
  addBusy(o, b->busy);
  o.add("; tls ");
  if (b->tlsHolder) {
    o.name(b->tlsHolder, AR_HEAPTRAP_NAME_LEN - 1);
    o.add(" held %lu ms", (unsigned long)b->tlsAgeMs);
  } else {
    o.add("free");
  }
  if (b->notIdle) o.add("; not idle by the give-up time");
  o.add("\n");
  return o.done();
}
