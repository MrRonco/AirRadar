// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_gate.cpp — see cloud_gate.h.
#include "cloud_gate.h"
#include "../config.h"

static_assert(AR_CLOUD_BACKOFF_CAP_MS >= AR_POLL_CLOUD_MS,
              "the cloud backoff cap must not be shorter than its first step");
static_assert(AR_POLL_CLOUD_MS > AR_POLL_LOCAL_MS,
              "the first step must outlast a local poll, or a failing cloud is retried every poll");

void cloudGateInit(CloudGate& g) { backoffInit(g.bo, AR_POLL_CLOUD_MS, AR_CLOUD_BACKOFF_CAP_MS); }

bool cloudGateAfterLocal(CloudGate& g, FeedOutcome local, uint32_t nowMs) {
  if (feedAfterLocal(local, false, true) != FEEDN_TRY_CLOUD) {
    backoffReset(g.bo);                 // the feeder answered: start afresh next time
    return false;
  }
  return backoffReady(g.bo, nowMs);
}

void cloudGateResult(CloudGate& g, CloudResult r, uint32_t nowMs) {
  if (r == CLOUD_OK) backoffReset(g.bo);
  else if (r == CLOUD_FAILED) backoffFail(g.bo, nowMs);
  // CLOUD_NOT_TRIED: nothing was attempted, so nothing is learned.
}

uint32_t cloudGateWaitMs(const CloudGate& g, uint32_t nowMs) {
  return backoffReady(g.bo, nowMs) ? 0 : g.bo.untilMs - nowMs;
}

uint16_t cloudGateFails(const CloudGate& g) { return g.bo.fails; }
