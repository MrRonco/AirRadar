// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fetch_budget.cpp — see fetch_budget.h.
#include "fetch_budget.h"

void budgetStart(FetchBudget& b, uint32_t nowMs, uint32_t totalMs, uint32_t idleMs,
                 size_t maxBytes) {
  b.startMs = nowMs;
  b.lastMs = nowMs;
  b.totalMs = totalMs;
  b.idleMs = idleMs;
  b.maxBytes = maxBytes;
  b.got = 0;
}

void budgetGot(FetchBudget& b, uint32_t nowMs, size_t n) {
  if (!n) return;
  b.got += n;
  b.lastMs = nowMs;
}

BudgetStop budgetCheck(const FetchBudget& b, uint32_t nowMs) {
  if (b.maxBytes && b.got >= b.maxBytes) return BUDGET_BYTES;
  // Unsigned differences: correct across the 49.7-day millis() wrap.
  if (b.totalMs && (uint32_t)(nowMs - b.startMs) >= b.totalMs) return BUDGET_TOTAL;
  if (b.idleMs && (uint32_t)(nowMs - b.lastMs) >= b.idleMs) return BUDGET_IDLE;
  return BUDGET_OK;
}

const char* budgetStopName(BudgetStop s) {
  switch (s) {
    case BUDGET_OK:    return "ok";
    case BUDGET_TOTAL: return "deadline";
    case BUDGET_IDLE:  return "idle";
    case BUDGET_BYTES: return "too_big";
  }
  return "?";
}
