// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// req_deadline.cpp — see req_deadline.h.
#include "req_deadline.h"

void reqDeadlineInit(ReqDeadline& d) { d = ReqDeadline{0, 0, 0, 0, false, false, false}; }

void reqDeadlineArm(ReqDeadline& d, uint32_t nowMs, uint32_t limitMs, uint32_t maxBytes) {
  d = ReqDeadline{nowMs, limitMs, 0, maxBytes, true, false, false};
}

void reqDeadlineDisarm(ReqDeadline& d) { reqDeadlineInit(d); }

bool reqDeadlineCheck(ReqDeadline& d, uint32_t nowMs) {
  if (!d.armed) return false;
  if (!d.passed && ((uint32_t)(nowMs - d.startMs) >= d.limitMs || d.bytes >= d.maxBytes))
    d.passed = true;                       // latched: a wrapped clock cannot reopen it
  return d.passed;
}

size_t reqDeadlineAllow(const ReqDeadline& d, size_t want) {
  if (!d.armed) return want;
  if (d.passed || d.bytes >= d.maxBytes) return 0;
  const size_t left = (size_t)(d.maxBytes - d.bytes);
  return want < left ? want : left;
}

void reqDeadlineCount(ReqDeadline& d, size_t n) {
  if (!d.armed) return;
  const uint64_t sum = (uint64_t)d.bytes + n;
  d.bytes = sum > d.maxBytes ? d.maxBytes : (uint32_t)sum;   // saturates at the cap
}

void reqDeadlinePend(ReqDeadline& d, uint32_t limitMs, uint32_t maxBytes) {
  d = ReqDeadline{0, limitMs, 0, maxBytes, false, false, true};
}

void reqDeadlineConnected(ReqDeadline& d, uint32_t nowMs) {
  if (!d.pending) return;                  // once only: a second connect does not restart it
  reqDeadlineArm(d, nowMs, d.limitMs, d.maxBytes);
}
