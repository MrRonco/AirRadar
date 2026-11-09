// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_gate.cpp — see cloud_gate.h. RED STUB: round 1's behaviour behind
// the round-2 interface (no floor, no kick or Wi-Fi reset, nothing counted,
// no failure classes).
#include "cloud_gate.h"
#include "../config.h"

const char* cloudFailName(CloudFail) { return "none"; }
CloudFail cloudFailClass(int, bool, bool, bool, FeedParseErr) { return CF_NONE; }

CloudGate cloudGateMake() {
  CloudGate g{};
  backoffInit(g.bo, AR_POLL_CLOUD_MS, AR_CLOUD_BACKOFF_CAP_MS);
  return g;
}

bool cloudPassBegin(CloudGate&, bool wifiUp, uint32_t, uint32_t) { return wifiUp; }

CloudPass cloudPassPlan(CloudGate& g, FeedOutcome local, uint32_t nowMs) {
  if (feedAfterLocal(local, false, true) != FEEDN_TRY_CLOUD) {
    backoffReset(g.bo);
    return local == FEED_OK ? CPASS_LOCAL_OK : CPASS_FAIL;
  }
  return backoffReady(g.bo, nowMs) ? CPASS_TRY_CLOUD : CPASS_FAIL;
}

void cloudGateResult(CloudGate& g, CloudResult r, CloudFail, uint32_t nowMs) {
  if (r == CLOUD_OK) backoffReset(g.bo);
  else if (r == CLOUD_FAILED) backoffFail(g.bo, nowMs);
}

uint32_t cloudGateWaitMs(const CloudGate& g, uint32_t nowMs) {
  return backoffReady(g.bo, nowMs) ? 0 : g.bo.untilMs - nowMs;
}

uint16_t cloudGateFails(const CloudGate& g) { return g.bo.fails; }
