// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// multipart.cpp — see multipart.h.
#include "multipart.h"
#include <string.h>

namespace {
enum : uint8_t { ST_OPEN, ST_AFTER, ST_HDR, ST_BODY, ST_DONE };

char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

bool eqNoCase(const char* a, size_t alen, const char* lit) {
  const size_t n = strlen(lit);
  if (alen != n) return false;
  for (size_t i = 0; i < n; i++)
    if (lower(a[i]) != lit[i]) return false;
  return true;
}

bool isSpace(char c) { return c == ' ' || c == '\t'; }

// RFC 2046 bchars: DIGIT / ALPHA / ' ( ) + _ , - . / : = ? and space.
bool isBchar(char c) {
  if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
  return strchr("'()+_,-./:=? ", c) != nullptr && c != '\0';
}

MpStatus fail(MpScan* s, const char* why) {
  s->status = MP_ERROR;
  s->err = why;
  return s->status;
}

// Walks "a=b; c=\"d;e\"" and reports each parameter's name and value.
// Returns false on a syntax error. `fn` returns true to stop early.
template <typename Fn>
bool eachParam(const char* v, size_t len, size_t i, Fn fn) {
  while (i < len) {
    while (i < len && isSpace(v[i])) i++;
    if (i == len) return true;
    if (v[i] != ';') return false;
    i++;
    while (i < len && isSpace(v[i])) i++;
    const size_t name = i;
    while (i < len && v[i] != '=' && v[i] != ';' && !isSpace(v[i])) i++;
    const size_t nameLen = i - name;
    if (i == len || v[i] != '=') return false;
    i++;
    size_t val = i, valLen;
    if (i < len && v[i] == '"') {
      val = ++i;
      while (i < len && v[i] != '"') i++;
      if (i == len) return false;
      valLen = i++ - val;
    } else {
      while (i < len && v[i] != ';' && !isSpace(v[i])) i++;
      valLen = i - val;
    }
    if (fn(v + name, nameLen, val, valLen)) return true;
  }
  return true;
}

// "form-data" then parameters; filename= (or filename*=) marks a file part.
bool parseDisposition(MpScan* s, const char* v, size_t len) {
  size_t i = 0;
  while (i < len && isSpace(v[i])) i++;
  const size_t t = i;
  while (i < len && v[i] != ';' && !isSpace(v[i])) i++;
  if (!eqNoCase(v + t, i - t, "form-data")) return false;
  bool file = false;
  const bool ok = eachParam(v, len, i, [&](const char* n, size_t nl, size_t, size_t) {
    if (eqNoCase(n, nl, "filename") || eqNoCase(n, nl, "filename*")) file = true;
    return false;
  });
  s->isFile = file;
  return ok;
}

MpStatus headerLine(MpScan* s, const MpSink& sink) {
  if (s->llen == 0) {                                      // end of this part's headers
    if (!s->disposition) return fail(s, "part has no Content-Disposition");
    s->parts++;
    s->st = ST_BODY;
    s->m = 0;
    if (!sink.partStart(sink.ctx, s->isFile)) s->status = MP_STOPPED;
    return s->status;
  }
  if (++s->lines > MP_HEADER_LINES) return fail(s, "too many part headers");
  const char* colon = (const char*)memchr(s->line, ':', s->llen);
  if (!colon) return fail(s, "part header without a colon");
  const size_t nameLen = (size_t)(colon - s->line);
  if (eqNoCase(s->line, nameLen, "content-disposition")) {
    if (s->disposition) return fail(s, "two Content-Disposition headers");
    s->disposition = true;
    if (!parseDisposition(s, colon + 1, s->llen - nameLen - 1))
      return fail(s, "Content-Disposition is not form-data");
  }
  s->llen = 0;
  return s->status;
}

MpStatus headerByte(MpScan* s, char c, const MpSink& sink) {
  if (s->cr) {
    s->cr = false;
    if (c != '\n') return fail(s, "bare CR in a part header");
    return headerLine(s, sink);
  }
  if (c == '\r') { s->cr = true; return s->status; }
  if (c == '\n') return fail(s, "bare LF in a part header");
  if (s->llen >= MP_LINE_MAX) return fail(s, "part header line too long");
  s->line[s->llen++] = c;
  return s->status;
}

// After a boundary: CRLF opens the next part, "--" closes the body.
MpStatus afterByte(MpScan* s, char c) {
  s->tail[s->tlen++] = c;
  if (s->tlen == 1) return (c == '\r' || c == '-') ? s->status : fail(s, "junk after a boundary");
  if (s->tail[0] == '\r' && c == '\n') {
    s->st = ST_HDR;
    s->llen = 0;
    s->lines = 0;
    s->cr = s->disposition = s->isFile = false;
    return s->status;
  }
  if (s->tail[0] == '-' && c == '-') {
    if (!s->parts) return fail(s, "body has no parts");
    s->st = ST_DONE;
    s->status = MP_DONE;
    return s->status;
  }
  return fail(s, "junk after a boundary");
}

MpStatus openByte(MpScan* s, char c) {
  if (c != s->delim[2 + s->m]) return fail(s, "body does not open with the boundary");
  if (2 + ++s->m == s->dlen) {
    s->st = ST_AFTER;
    s->tlen = 0;
    s->m = 0;
  }
  return s->status;
}

bool emit(MpScan* s, const MpSink& sink, const uint8_t* p, size_t n) {
  if (!n || sink.data(sink.ctx, p, n)) return true;
  s->status = MP_STOPPED;
  return false;
}

// Part data up to the delimiter. The delimiter holds exactly one CR, at its
// start (mpInit refuses a boundary with one), so on a mismatch the only
// place a new match can begin is the mismatching byte itself: the bytes
// matched so far are data, and they are delim[0..m) verbatim.
size_t bodyScan(MpScan* s, const uint8_t* p, size_t i, size_t n, const MpSink& sink) {
  size_t run = i;                                   // start of plain data; valid while m == 0
  for (; i < n; i++) {
    const char c = (char)p[i];
    if (c == s->delim[s->m]) {
      if (s->m == 0 && !emit(s, sink, p + run, i - run)) return n;
      if (++s->m == s->dlen) {
        s->m = 0;
        sink.partEnd(sink.ctx);
        s->st = ST_AFTER;
        s->tlen = 0;
        return i + 1;
      }
    } else if (s->m) {
      if (!emit(s, sink, (const uint8_t*)s->delim, s->m)) return n;
      s->m = (c == '\r') ? 1 : 0;
      run = i;
    }
  }
  if (s->m == 0) emit(s, sink, p + run, n - run);
  return n;
}
}  // namespace

bool mpBoundaryValid(const char* b, size_t len) {
  if (!b || len == 0 || len > MP_BOUNDARY_MAX || b[len - 1] == ' ') return false;
  for (size_t i = 0; i < len; i++)
    if (!isBchar(b[i])) return false;
  return true;
}

bool mpInit(MpScan* s, const char* boundary, size_t len) {
  memset(s, 0, sizeof(*s));
  s->status = MP_ERROR;
  s->err = "bad boundary";
  if (!mpBoundaryValid(boundary, len)) return false;
  memcpy(s->delim, "\r\n--", 4);
  memcpy(s->delim + 4, boundary, len);
  s->dlen = 4 + len;
  s->st = ST_OPEN;
  s->status = MP_MORE;
  s->err = nullptr;
  return true;
}

MpStatus mpFeed(MpScan* s, const uint8_t* p, size_t n, const MpSink& sink) {
  size_t i = 0;
  while (i < n && s->status == MP_MORE) {
    if (s->st == ST_BODY) { i = bodyScan(s, p, i, n, sink); continue; }
    const char c = (char)p[i++];
    if (s->st == ST_OPEN) openByte(s, c);
    else if (s->st == ST_AFTER) afterByte(s, c);
    else headerByte(s, c, sink);
  }
  return s->status;
}

MpStatus mpEnd(MpScan* s) {
  if (s->status == MP_MORE) fail(s, "body ended before the closing boundary");
  return s->status;
}

// Index just past the media type, or 0 if it is not multipart/form-data.
static size_t formDataEnd(const char* v, size_t len) {
  size_t i = 0;
  while (i < len && isSpace(v[i])) i++;
  const size_t t = i;
  while (i < len && v[i] != ';' && !isSpace(v[i])) i++;
  return eqNoCase(v + t, i - t, "multipart/form-data") ? i : 0;
}

bool mpIsFormData(const char* v, size_t len) { return formDataEnd(v, len) != 0; }

bool mpBoundaryOf(const char* v, size_t len, size_t* off, size_t* blen) {
  const size_t i = formDataEnd(v, len);
  if (!i) return false;
  bool found = false;
  const bool ok = eachParam(v, len, i, [&](const char* n, size_t nl, size_t val, size_t vl) {
    if (!eqNoCase(n, nl, "boundary")) return false;
    *off = val;
    *blen = vl;
    found = vl > 0;
    return true;
  });
  return ok && found;
}

MpDriveResult mpDrive(MpScan* s, const MpSink& sink, const MpRecvOps& io, size_t contentLength,
                      const MpDriveLimits& lim, uint8_t* buf, size_t cap) {
  FetchBudget b;
  budgetStart(b, io.now(io.ctx), lim.totalMs, lim.idleMs, 0);
  size_t left = contentLength;
  while (left) {
    const BudgetStop stop = budgetCheck(b, io.now(io.ctx));
    if (stop == BUDGET_TOTAL) return MPD_TOTAL;
    if (stop == BUDGET_IDLE) return MPD_IDLE;
    const size_t want = left < cap ? left : cap;
    const int got = io.recv(io.ctx, buf, want);
    if (got < 0 || (size_t)got > want) return MPD_CLOSED;
    if (got == 0) { io.wait(io.ctx, lim.sliceMs); continue; }
    budgetGot(b, io.now(io.ctx), (size_t)got);
    left -= (size_t)got;
    const MpStatus st = mpFeed(s, buf, (size_t)got, sink);
    if (st == MP_ERROR) return MPD_MALFORMED;
    if (st == MP_STOPPED) return MPD_STOPPED;
  }
  return mpEnd(s) == MP_DONE ? MPD_OK : MPD_MALFORMED;
}

const char* mpDriveResultName(MpDriveResult r) {
  switch (r) {
    case MPD_OK:        return "ok";
    case MPD_MALFORMED: return "malformed";
    case MPD_STOPPED:   return "refused";
    case MPD_IDLE:      return "idle";
    case MPD_TOTAL:     return "deadline";
    case MPD_CLOSED:    return "closed";
  }
  return "?";
}
