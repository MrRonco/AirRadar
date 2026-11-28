// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// req_gate.h — decide whether a peeked HTTP request may be handed to WebServer.
//
// The core's WebServer parses the request synchronously inside loop(): every
// readStringUntil() and body read waits up to HTTP_MAX_POST_WAIT (5 s) per
// idle gap, and the gap restarts on every byte. A client that drips one byte
// every few seconds held LVGL, touch and the feeder for as long as it liked,
// password or not, because authed() only runs after the parse (review S4).
//
// The fix keeps the stock parser and changes WHEN it runs: the server peeks
// at the socket without consuming anything, and only once the head -- and for
// a bounded body, the body too -- is already sitting in the receive buffer is
// the request handed over, so the parse never waits. This function is the
// decision; svc/web_gate.cpp does the peeking.
//
// Plain C++17, no Arduino types.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct ReqGateLimits {
  size_t      lineMax;     // request line, CRLF included
  size_t      headMax;     // whole head through the blank line (= peek size)
  unsigned    headerMax;   // header lines
  size_t      bodyMax;     // Content-Length cap, except on uploadPath
  size_t      uploadMax;   // Content-Length cap on uploadPath
  uint32_t    deadlineMs;  // head (+ bounded body) must arrive within this
  const char* uploadPath;  // the one route whose body streams (multipart OTA)
};

enum ReqGateVerdict { RG_WAIT, RG_PASS, RG_REJECT };

// A header value within the peek; len 0 = not sent (or sent empty).
struct ReqSpan {
  size_t off, len;
};

struct ReqGateResult {
  ReqGateVerdict verdict;
  int    status;          // HTTP status to send on RG_REJECT
  size_t headLen;         // bytes through the blank line (RG_PASS)
  size_t contentLength;
  bool   upload;          // POST on uploadPath, with a multipart/form-data head
  size_t authOff, authLen;  // Authorization value within the peek (0,0 = none)
  // R3-S7: /update bypasses the stock parser, so everything its pre-auth
  // checks comes from here. Filled for every request; on uploadPath each
  // of these headers may appear at most once.
  ReqSpan host, origin, fetchSite, fetchMode, fetchDest;
  ReqSpan boundary;       // multipart boundary (upload only)
};

// peek/n: the bytes at the front of the socket, never consumed. avail: every
// byte the socket held (FIONREAD) when sampled, which can exceed n when a
// body follows the head. elapsedMs: since accept().
//
// lwIP's MSG_PEEK returns at most the first queued segment, so the head must
// arrive in one segment (MSS 1436). Browsers, curl and the common HTTP
// libraries send it in one write; a head split across segments is refused
// with 431 rather than waited on.
//
// An empty peek (n == 0) is never judged truncated, whatever avail says.
// That rule is the fix for the v7.3.0 414: lwIP fills the socket from core 0
// while loop() peeks on core 1, so a request can land between the peek and
// the count, and "nothing peeked, ~150 counted" read as a split head (1 in
// 400 on the panel). An empty peek has nothing to judge, so it waits, under
// the same deadline, in either call order.
//
// avail should still be counted BEFORE the peek (defence in depth): then a
// later arrival can only raise n above avail, and avail > n keeps meaning
// "bytes queued behind the peeked segment" rather than "bytes that arrived
// in between". Pass the count through reqGateAvail().
ReqGateResult reqGateInspect(const char* peek, size_t n, size_t avail,
                             uint32_t elapsedMs, const ReqGateLimits& lim);

// avail for reqGateInspect from a FIONREAD taken before the peek: the count,
// raised to the peek's n when it is smaller (bytes that landed after the
// count), negative, or unusable (countOk false: the ioctl failed). Never
// lowered. A failed count therefore yields n, which turns split-head
// detection off for that pass: a split head waits (408 at the deadline)
// instead of 431 at once, and the next pass counts again.
size_t reqGateAvail(bool countOk, long count, size_t peeked);

// "Basic <base64(user:pass)>" against the expected credentials, scheme
// case-insensitive, compared in constant time over the encoded form.
bool basicAuthMatches(const char* hdr, size_t len, const char* user, const char* pass);

// R4-S1: may a body method off uploadPath carry this Content-Type value? Absent
// or blank, application/x-www-form-urlencoded, application/json or text/plain
// (any case, optionally with parameters), after trimming every isspace() byte
// at both ends -- the trim the core applies before it tests for "multipart/".
bool reqBodyTypeAllowed(const char* v, size_t len);
