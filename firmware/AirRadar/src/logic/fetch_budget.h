// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// fetch_budget.h — an overall deadline for one HTTP body (security review C8).
//
// HTTPClient's setTimeout() bounds each wait for a byte, not the transfer, so
// an upstream that sends one byte every few seconds -- or an endless body the
// filter ignores -- held a fetch (and its in-progress flag, and for TLS the
// single slot) for as long as it liked. A budget has three independent
// stops: total time since the body began, idle time since the last byte, and
// a byte cap. Pure arithmetic on millis(), wrap-safe.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum BudgetStop : uint8_t { BUDGET_OK, BUDGET_TOTAL, BUDGET_IDLE, BUDGET_BYTES };

struct FetchBudget {
  uint32_t startMs, lastMs, totalMs, idleMs;
  size_t   maxBytes, got;
};

void budgetStart(FetchBudget& b, uint32_t nowMs, uint32_t totalMs, uint32_t idleMs,
                 size_t maxBytes);
void budgetGot(FetchBudget& b, uint32_t nowMs, size_t n);
// Why to stop now, or BUDGET_OK. A zero limit disables that stop.
BudgetStop budgetCheck(const FetchBudget& b, uint32_t nowMs);
const char* budgetStopName(BudgetStop s);
