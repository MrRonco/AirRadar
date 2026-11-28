// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// send_budget.cpp — see send_budget.h.
#include "send_budget.h"

void sendBudgetStart(SendBudget& b, uint32_t nowMs, uint32_t totalMs, uint32_t sliceMs) {
  b = SendBudget{nowMs, totalMs, sliceMs, 0, false, false};
}

size_t sendBudgetWrite(SendBudget& b, const SendOps& ops, const uint8_t* p, size_t n) {
  size_t done = 0;
  while (!b.spent && done < n) {
    const uint32_t elapsed = ops.now(ops.ctx) - b.startMs;   // wrap-safe
    if (elapsed >= b.totalMs) {
      b.spent = true;
      break;
    }
    const int r = ops.send(ops.ctx, p + done, n - done);
    if (r < 0) {
      b.failed = true;
      b.spent = true;
      break;
    }
    if (r > 0) {
      const size_t k = (size_t)r < n - done ? (size_t)r : n - done;
      done += k;
      b.sent += k;
      continue;
    }
    const uint32_t left = b.totalMs - elapsed;
    ops.wait(ops.ctx, left < b.sliceMs ? left : b.sliceMs);
  }
  return done;
}
