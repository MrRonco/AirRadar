// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// req_deadline.h — an absolute deadline for the part of a request the body
// budget cannot see (security review of rule 41, M2).
//
// DeadlineStream bounds a BODY. Before it exists, HTTPClient's
// handleHeaderResponse() (HTTPClient.cpp:1200-1280) reads the status line
// and headers with readStringUntil('\n'): no length bound, and its idle
// clock restarts on every line, so a peer -- and under setInsecure() that is
// anyone on the path -- can drip header bytes for as long as it likes while
// the feeder task, g_fetchInProgress and the single TLS slot are held. The
// cloud request now reads through net/deadline_client.h, which consults
// this: past the deadline every read fails at once.
//
// It also caps the BYTES read in that phase: readStringUntil() grows one
// String until it sees '\n', so a fast peer that never sends one exhausts
// the heap well inside any deadline. Past the cap the deadline has passed.
//
// Latching: once passed it stays passed, so a later millis() wrap (an
// elapsed time past 49.7 days reads small again) cannot reopen it.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct ReqDeadline {
  uint32_t startMs, limitMs;
  uint32_t bytes, maxBytes;
  bool     armed, passed;
  bool     pending;          // reqDeadlinePend(): armed at the next reqDeadlineConnected()
};

// Not armed: never passes, and caps nothing.
void reqDeadlineInit(ReqDeadline& d);
// Passes limitMs after nowMs, or once maxBytes have been counted (either
// 0: passed at once).
void reqDeadlineArm(ReqDeadline& d, uint32_t nowMs, uint32_t limitMs, uint32_t maxBytes);
// Arm it when the connection is up rather than now (code re-check 1): the
// TCP connect and the TLS handshake have bounds of their own, so the budget
// goes to the request and the response alone. Until then nothing passes.
void reqDeadlinePend(ReqDeadline& d, uint32_t limitMs, uint32_t maxBytes);
// The connection is up: a pending deadline starts now. Once only.
void reqDeadlineConnected(ReqDeadline& d, uint32_t nowMs);
// The headers are in: the body has its own budget from here on. Clears a
// pending deadline too.
void reqDeadlineDisarm(ReqDeadline& d);
// True once the deadline has passed (and from then on, until disarmed).
bool reqDeadlineCheck(ReqDeadline& d, uint32_t nowMs);
// How many of `want` bytes may be read now: all of them when not armed,
// never more than the cap leaves.
size_t reqDeadlineAllow(const ReqDeadline& d, size_t want);
// n bytes were read (ignored when not armed).
void reqDeadlineCount(ReqDeadline& d, size_t n);
