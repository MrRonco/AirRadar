// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// auth_throttle.h — per-client back-off for failed Basic-auth attempts
// (review S12). A password guarding /update is only as strong as the number
// of guesses it allows; nothing limited them, and a LAN client could try as
// fast as the server answered.
//
// Only an attempt that CARRIES credentials and gets them wrong counts: a
// browser's first request never has an Authorization header, and counting
// that 401 would lock out every legitimate login. Free failures first, then a
// lockout that doubles per further failure up to a cap; a success or a quiet
// period forgets the client. The table is small and fixed; when it is full
// the stalest unlocked entry is reused, so a flood of new addresses cannot
// evict a client that is currently locked out; and if every slot is locked,
// untracked clients are refused too (fail closed) until one expires. The
// touchscreen is never throttled.
//
// Plain C++17, no Arduino types. Times are millis() and wrap-safe.
#pragma once
#include <stdint.h>

#define AUTH_THROTTLE_SLOTS 8

struct AuthThrottleLimits {
  uint8_t  freeFails;     // failures allowed before the first lockout
  uint32_t baseLockMs;    // first lockout; doubles per failure after it
  uint32_t maxLockMs;     // cap
  uint32_t forgetMs;      // a client quiet this long starts again from zero
};

struct AuthThrottle {
  struct Entry {
    uint32_t ip;          // IPv4 as a host-order integer; 0 = slot unused
    uint8_t  fails;
    uint32_t lastMs;      // last failure
    uint32_t lockUntilMs;
    bool     locked;
  } e[AUTH_THROTTLE_SLOTS];
};

void authThrottleInit(AuthThrottle* t);
// True while ip is locked out; *retryS (if non-null) is the seconds left,
// at least 1, for a Retry-After header.
bool authThrottleBlocked(AuthThrottle* t, uint32_t ip, uint32_t nowMs,
                         const AuthThrottleLimits& lim, uint32_t* retryS);
void authThrottleFail(AuthThrottle* t, uint32_t ip, uint32_t nowMs, const AuthThrottleLimits& lim);
void authThrottleSuccess(AuthThrottle* t, uint32_t ip);
