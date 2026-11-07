// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// multipart.h — the /update body, read with deadlines (reviews R3-S1, R3-S7).
//
// The stock WebServer reads a multipart body with _parseForm, synchronously in
// loop(). Every line read waits up to 5 s, and its loops end only on a
// boundary line they recognise -- so a body that starts correctly and then
// says anything else, or nothing, held loop() for ever. R3-S1 keeps every
// other route away from it; this replaces it for the one route that needs
// multipart, so a malformed or stalled upload, authenticated or not, ends
// within a known time instead of never.
//
// Two layers, both pure:
//   MpScan  a push parser for multipart/form-data. Strict on purpose: the
//           body must open with the boundary (no preamble), each part needs
//           a Content-Disposition, header lines are short and few. It never
//           buffers part data; bytes are handed on as they arrive, and a
//           delimiter split across reads is matched across reads.
//   mpDrive reads the body from a socket through callbacks, never past
//           Content-Length, under a total and an idle deadline
//           (logic/fetch_budget), and feeds the scanner.
//
// Plain C++17, no Arduino types.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "fetch_budget.h"

#define MP_BOUNDARY_MAX 70     // RFC 2046
#define MP_LINE_MAX     256    // one part-header line
#define MP_HEADER_LINES 8      // per part

struct MpSink {
  void* ctx;
  bool (*partStart)(void* ctx, bool isFile);                // false: stop
  bool (*data)(void* ctx, const uint8_t* p, size_t n);      // false: stop
  void (*partEnd)(void* ctx);
};

enum MpStatus { MP_MORE, MP_DONE, MP_ERROR, MP_STOPPED };

struct MpScan {
  char        delim[4 + MP_BOUNDARY_MAX + 1];   // "\r\n--" boundary
  size_t      dlen;
  uint8_t     st;
  size_t      m;                                // delimiter bytes matched so far
  char        line[MP_LINE_MAX];
  size_t      llen;
  unsigned    lines;
  bool        cr, disposition, isFile;
  char        tail[2];
  uint8_t     tlen;
  unsigned    parts;
  MpStatus    status;
  const char* err;                              // why, on MP_ERROR
};

// False if the boundary is empty, longer than 70, or holds a byte RFC 2046
// does not allow (the delimiter search relies on it holding no CR).
bool mpInit(MpScan* s, const char* boundary, size_t len);
MpStatus mpFeed(MpScan* s, const uint8_t* p, size_t n, const MpSink& sink);
// The body has ended: DONE if the closing delimiter was seen, else ERROR.
MpStatus mpEnd(MpScan* s);

// multipart/form-data; boundary=... (quoted or not), as the request gate sees
// the Content-Type value. Sets the boundary's offset and length within v.
bool mpBoundaryOf(const char* v, size_t len, size_t* off, size_t* blen);
// The media type (before any parameter) is multipart/form-data, any case.
bool mpIsFormData(const char* v, size_t len);
// The test mpInit applies: 1-70 RFC 2046 bchars, not ending in a space.
bool mpBoundaryValid(const char* b, size_t len);

struct MpRecvOps {
  void* ctx;
  int (*recv)(void* ctx, uint8_t* buf, size_t cap);   // >0 bytes, 0 none yet, <0 closed
  void (*wait)(void* ctx, uint32_t ms);               // until readable or ms
  uint32_t (*now)(void* ctx);
};

enum MpDriveResult {
  MPD_OK,          // the whole body arrived and parsed
  MPD_MALFORMED,   // the scanner refused it (s->err), or it ended early
  MPD_STOPPED,     // the sink refused a part or its data
  MPD_IDLE,        // no byte for idleMs
  MPD_TOTAL,       // the whole body took longer than totalMs
  MPD_CLOSED,      // the client went away
};

struct MpDriveLimits {
  uint32_t totalMs, idleMs, sliceMs;
};

MpDriveResult mpDrive(MpScan* s, const MpSink& sink, const MpRecvOps& io, size_t contentLength,
                      const MpDriveLimits& lim, uint8_t* buf, size_t cap);
const char* mpDriveResultName(MpDriveResult r);
