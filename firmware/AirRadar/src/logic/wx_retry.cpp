// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wx_retry.cpp — see wx_retry.h.
#include "wx_retry.h"

void wxRetryInit(WxRetry& r) { r.nextFailMs = AR_WX_FAIL_MS; }

uint32_t wxRetryAfterMs(WxRetry& r, WxOutcome o) {
  if (o == WXO_OK) {
    r.nextFailMs = AR_WX_FAIL_MS;              // an answer forgets the history
    return AR_POLL_WEATHER_MS;
  }
  // A lost race or a task that never started: the provider did nothing wrong.
  if (o == WXO_DEFERRED || o == WXO_NOT_STARTED) return AR_WX_RETRY_MS;
  const uint32_t d = r.nextFailMs;               // WXO_FAILED, or anything unknown
  const uint64_t next = (uint64_t)d * 2u;
  r.nextFailMs = next > AR_POLL_WEATHER_MS ? (uint32_t)AR_POLL_WEATHER_MS : (uint32_t)next;
  return d;
}
