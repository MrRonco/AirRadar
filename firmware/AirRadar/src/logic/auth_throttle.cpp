// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// auth_throttle.cpp — see auth_throttle.h.
#include "auth_throttle.h"
#include <string.h>

static bool after(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }  // a later than b

void authThrottleInit(AuthThrottle* t) { memset(t, 0, sizeof(*t)); }

static AuthThrottle::Entry* find(AuthThrottle* t, uint32_t ip) {
  if (!ip) return nullptr;
  for (auto& e : t->e)
    if (e.ip == ip) return &e;
  return nullptr;
}

// Lazily expire: a lock that ran out stays counted (so the next failure
// doubles), but a client quiet for forgetMs is forgotten.
static void age(AuthThrottle::Entry* e, uint32_t now, const AuthThrottleLimits& lim) {
  if (!e || !e->ip) return;
  if (e->locked && !after(e->lockUntilMs, now)) e->locked = false;
  if (!e->locked && (uint32_t)(now - e->lastMs) >= lim.forgetMs) memset(e, 0, sizeof(*e));
}

static uint32_t secondsLeft(const AuthThrottle::Entry* e, uint32_t now) {
  return (e->lockUntilMs - now + 999u) / 1000u;
}

bool authThrottleBlocked(AuthThrottle* t, uint32_t ip, uint32_t nowMs,
                         const AuthThrottleLimits& lim, uint32_t* retryS) {
  if (retryS) *retryS = 0;
  AuthThrottle::Entry* e = find(t, ip);
  age(e, nowMs, lim);
  if (e && e->ip) {
    if (!e->locked) return false;
    if (retryS) *retryS = secondsLeft(e, nowMs);
    return true;
  }
  // Untracked client. If every slot is held by a locked-out client, more
  // addresses than slots are guessing at once: fail closed until one expires,
  // rather than let the ninth address guess untracked.
  const AuthThrottle::Entry* soonest = nullptr;
  for (auto& s : t->e) {
    age(&s, nowMs, lim);
    if (!s.ip || !s.locked) return false;
    if (!soonest || after(soonest->lockUntilMs, s.lockUntilMs)) soonest = &s;
  }
  if (retryS) *retryS = secondsLeft(soonest, nowMs);
  return true;
}

static AuthThrottle::Entry* slotFor(AuthThrottle* t, uint32_t ip, uint32_t now,
                                    const AuthThrottleLimits& lim) {
  AuthThrottle::Entry* e = find(t, ip);
  age(e, now, lim);                                  // a quiet client starts from zero
  if (e && e->ip) return e;
  AuthThrottle::Entry* victim = nullptr;
  for (auto& s : t->e) {
    age(&s, now, lim);
    if (!s.ip) return &s;
    if (s.locked) continue;                          // never evict a locked client
    if (!victim || after(victim->lastMs, s.lastMs)) victim = &s;
  }
  return victim;                                     // null: every slot locked
}

void authThrottleFail(AuthThrottle* t, uint32_t ip, uint32_t nowMs, const AuthThrottleLimits& lim) {
  if (!ip) return;
  AuthThrottle::Entry* e = slotFor(t, ip, nowMs, lim);
  if (!e) return;
  if (e->ip != ip) { memset(e, 0, sizeof(*e)); e->ip = ip; }
  if (e->fails < 255) e->fails++;
  e->lastMs = nowMs;
  if (e->fails <= lim.freeFails) return;
  const unsigned over = (unsigned)(e->fails - lim.freeFails - 1);   // 0 on the first lock
  uint64_t lock = (uint64_t)lim.baseLockMs << (over > 20 ? 20 : over);
  if (lock > lim.maxLockMs) lock = lim.maxLockMs;
  e->locked = true;
  e->lockUntilMs = nowMs + (uint32_t)lock;
}

void authThrottleSuccess(AuthThrottle* t, uint32_t ip) {
  AuthThrottle::Entry* e = find(t, ip);
  if (e) memset(e, 0, sizeof(*e));
}
