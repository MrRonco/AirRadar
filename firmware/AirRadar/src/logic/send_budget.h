// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// send_budget.h — a total deadline for writing one HTTP response (review R2-S2).
//
// The request gate (req_gate) stopped a slow SENDER holding loop(); the
// response was still written by NetworkClient::write, which selects for 1 s,
// retries 10 times and resets the retry count on every byte that leaves. A
// client that reads nothing held loop() ~10 s per request; one that reads a
// few bytes every second held it for as long as it liked -- minutes for the
// 1.15 MB /screen.bmp -- with no password on a default device.
//
// A SendBudget is one response's allowance of wall time, shared by every
// write that makes up the response. Each write sends what the socket accepts
// without blocking and, while the socket is full, waits in short slices until
// the deadline. Once it is spent the write returns short and every later
// write on that response returns 0 at once, so the caller closes the socket
// and the parser abandons the rest. The bound on loop() per response is then
// totalMs plus one slice, whatever the client does.
//
// Plain C++17, no Arduino or lwIP types: the socket arrives as callbacks.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct SendOps {
  void* ctx;
  // Send without blocking: bytes accepted (>0), 0 if the socket is full,
  // <0 if it failed for good.
  int (*send)(void* ctx, const uint8_t* p, size_t n);
  // Wait up to `ms` for the socket to take more. May return early.
  void (*wait)(void* ctx, uint32_t ms);
  uint32_t (*now)(void* ctx);
};

struct SendBudget {
  uint32_t startMs;
  uint32_t totalMs;
  uint32_t sliceMs;   // longest single wait; the overrun past totalMs
  size_t   sent;      // bytes written on this response so far
  bool     spent;     // deadline reached: every later write returns 0
  bool     failed;    // the socket failed (spent is set too)
};

void sendBudgetStart(SendBudget& b, uint32_t nowMs, uint32_t totalMs, uint32_t sliceMs);
// Writes as much of p[0..n) as the budget allows; returns the bytes written.
// A short count means the budget is spent or the socket failed.
size_t sendBudgetWrite(SendBudget& b, const SendOps& ops, const uint8_t* p, size_t n);
