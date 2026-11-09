// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_gate.cpp — see cloud_gate.h.
#include "cloud_gate.h"
#include "../config.h"

static_assert(AR_CLOUD_BACKOFF_CAP_MS >= AR_POLL_CLOUD_MS,
              "the cloud backoff cap must not be shorter than its first step");
static_assert(AR_POLL_CLOUD_MS > AR_POLL_LOCAL_MS,
              "the first step must outlast a local poll, or a failing cloud is retried every poll");
static_assert(AR_CLOUD_MIN_GAP_MS > 2 * AR_POLL_LOCAL_MS,
              "the floor must outlast a flap (a local body, then a miss), or it floors nothing");

const char* cloudFailName(CloudFail f) {
  switch (f) {
    case CF_TRANSPORT:       return "transport";
    case CF_HTTP_STATUS:     return "http_status";
    case CF_FRAMING_REFUSED: return "framing_refused";
    case CF_BODY_FRAMING:    return "body_framing";
    case CF_BODY_BUDGET:     return "body_budget";
    case CF_PARSE:           return "parse";
    case CF_NONE:            break;
  }
  return "none";
}

CloudFail cloudFailClass(int httpCode, bool framingRefused, bool bodyFailed, bool bodyCut,
                         FeedParseErr perr) {
  if (httpCode <= 0) return CF_TRANSPORT;      // HTTPClient's errors are negative
  if (httpCode != 200) return CF_HTTP_STATUS;
  if (framingRefused) return CF_FRAMING_REFUSED;
  if (perr == FPE_OK) return CF_NONE;          // parsed, so already applied
  if (bodyFailed) return CF_BODY_FRAMING;
  if (bodyCut) return CF_BODY_BUDGET;
  return CF_PARSE;
}

CloudGate cloudGateMake() {
  CloudGate g{};
  backoffInit(g.bo, AR_POLL_CLOUD_MS, AR_CLOUD_BACKOFF_CAP_MS);
  g.lastFail = CF_NONE;
  return g;
}

static uint32_t floorLeftMs(const CloudGate& g, uint32_t nowMs) {
  if (!g.floorArmed) return 0;
  const uint32_t since = nowMs - g.lastFailEndMs;   // unsigned: wrap-safe
  return since >= AR_CLOUD_MIN_GAP_MS ? 0 : AR_CLOUD_MIN_GAP_MS - since;
}

// Once seen to have run out, the floor is forgotten: 49.7 days later the
// same elapsed arithmetic would read small again and shut it.
static void floorTick(CloudGate& g, uint32_t nowMs) {
  if (g.floorArmed && floorLeftMs(g, nowMs) == 0) g.floorArmed = false;
}

bool cloudPassBegin(CloudGate& g, bool wifiUp, uint32_t kickSeq, uint32_t nowMs) {
  floorTick(g, nowMs);
  if (kickSeq != g.kickSeq) {               // a user action: the situation changed
    g.kickSeq = kickSeq;
    backoffReset(g.bo);
  }
  if (!wifiUp) {
    backoffReset(g.bo);                     // so has this; the floor stays
    return false;
  }
  return true;
}

CloudPass cloudPassPlan(CloudGate& g, FeedOutcome local, uint32_t nowMs) {
  floorTick(g, nowMs);
  switch (feedAfterLocal(local, false, true)) {
    case FEEDN_TRY_CLOUD:
      return cloudGateWaitMs(g, nowMs) == 0 ? CPASS_TRY_CLOUD : CPASS_FAIL;
    case FEEDN_DONE:
      backoffReset(g.bo);                   // the feeder answered: start afresh next time
      return CPASS_LOCAL_OK;
    default:
      backoffReset(g.bo);                   // a body, unusable: it still answered
      return CPASS_FAIL;
  }
}

void cloudGateResult(CloudGate& g, CloudResult r, CloudFail why, uint32_t nowMs) {
  switch (r) {
    case CLOUD_OK:
      backoffReset(g.bo);
      g.floorArmed = false;                 // the poll cadence spaces a working cloud
      break;
    case CLOUD_FAILED:
      backoffFail(g.bo, nowMs);
      g.lastFailEndMs = nowMs;
      g.floorArmed = true;
      g.failuresTotal++;                    // the ONE increment site (rule 18)
      g.lastFail = (uint8_t)why;
      break;
    case CLOUD_NOT_TRIED:
      break;                                // nothing was attempted, so nothing is learned
  }
}

uint32_t cloudGateWaitMs(const CloudGate& g, uint32_t nowMs) {
  const uint32_t bo = backoffReady(g.bo, nowMs) ? 0 : g.bo.untilMs - nowMs;
  const uint32_t fl = floorLeftMs(g, nowMs);
  return bo > fl ? bo : fl;
}

uint16_t cloudGateFails(const CloudGate& g) { return g.bo.fails; }

bool cloudGateNoteUrl(CloudGate& g, bool formed, uint32_t kickSeq) {
  if (formed) {
    g.urlRefusedLogged = false;             // the next refusal is news again
    return false;
  }
  if (g.urlRefusedLogged && g.urlRefusedSeq == kickSeq) return false;
  g.urlRefusedLogged = true;
  g.urlRefusedSeq = kickSeq;
  return true;
}
