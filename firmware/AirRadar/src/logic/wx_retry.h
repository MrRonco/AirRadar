// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// wx_retry.h — when to ask for the weather again (code review round 2, N2).
//
// An answer waits AR_POLL_WEATHER_MS. Anything else asks again soon: a lost
// TLS race, or a task that could not be spawned (review round 3, N5), after
// AR_WX_RETRY_MS every time (the provider did nothing wrong); a failure --
// transport, HTTP status, a header or body deadline, a payload without its
// "current" block -- after AR_WX_FAIL_MS (60 s, round 3 N6: at 30 s a
// half-dead host held the TLS slot about 25 s of every 55 s), doubling on
// each further failure up to AR_POLL_WEATHER_MS, so a provider that stays
// down is asked no more often than a working one is after a few minutes.
// Before, only the lost race retried soon, and a 10 s header cut blanked the
// card for 15 min. Pure logic, no clock: the caller schedules the delay.
#pragma once
#include <stdint.h>
#include "../config.h"

enum WxOutcome : uint8_t { WXO_OK, WXO_DEFERRED, WXO_FAILED, WXO_NOT_STARTED };

struct WxRetry {
  uint32_t nextFailMs;      // the delay the next failure gets
};

void wxRetryInit(WxRetry& r);
// The delay before the next poll, after a task that ended with `o`.
uint32_t wxRetryAfterMs(WxRetry& r, WxOutcome o);
