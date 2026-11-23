// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wx_retry.cpp — see wx_retry.h.
#include "wx_retry.h"

void wxRetryInit(WxRetry& r) { r.nextFailMs = AR_WX_RETRY_MS; }

uint32_t wxRetryAfterMs(WxRetry& r, WxOutcome o) {
  if (o == WXO_OK) {
    r.nextFailMs = AR_WX_RETRY_MS;             // an answer forgets the history
    return AR_POLL_WEATHER_MS;
  }
  if (o == WXO_DEFERRED) return AR_WX_RETRY_MS;  // a lost race: the provider is fine
  const uint32_t d = r.nextFailMs;               // WXO_FAILED, or anything unknown
  const uint64_t next = (uint64_t)d * 2u;
  r.nextFailMs = next > AR_POLL_WEATHER_MS ? (uint32_t)AR_POLL_WEATHER_MS : (uint32_t)next;
  return d;
}
