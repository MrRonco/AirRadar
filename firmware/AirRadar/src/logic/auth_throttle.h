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
// Review R2-S7. A REPEAT of the last wrong credential from the same client is
// not a new guess and does not count: a console tab left open after a
// password change polls with the old one every few seconds, and counting
// those locked the owner's own machine out for up to 15 minutes. Repeating a
// guess tells a guesser nothing, so nothing is given away. The credential is
// remembered as a keyed 64-bit hash (the key is random per boot), never as
// text. A client is keyed by its IPv4 address, or by a hash of its IPv6
// address -- which (uint32_t)IPAddress turns into 0, the "no client" value
// that is never throttled.
//
// Plain C++17, no Arduino types. Times are millis() and wrap-safe.
#pragma once
#include <stddef.h>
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
    uint32_t ip;          // client key (authAddrKey); 0 = slot unused
    uint64_t lastCred;    // authCredHash of the last counted wrong credential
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
// `cred` is authCredHash of the wrong Authorization value; a repeat of the
// client's last one is not counted. 0 = unknown: always counted.
void authThrottleFail(AuthThrottle* t, uint32_t ip, uint32_t nowMs, const AuthThrottleLimits& lim,
                      uint64_t cred = 0);
void authThrottleSuccess(AuthThrottle* t, uint32_t ip);

// Keyed hash of a credential as sent; never 0.
uint64_t authCredHash(const char* s, size_t n, uint64_t key);
// Client key from the address bytes as stored (4 for IPv4, 16 for IPv6).
// IPv4 reads the four bytes as (uint32_t)IPAddress does; IPv6 is hashed and
// never 0. Any other length gives 0.
uint32_t authAddrKey(const uint8_t* b, size_t n);
