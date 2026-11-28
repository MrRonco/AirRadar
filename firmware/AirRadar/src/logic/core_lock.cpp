// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// core_lock.cpp — see core_lock.h.
#include "core_lock.h"

CoreLockPlan coreLockPlan(bool stackUp, bool callerHolds) {
  if (!stackUp) return CORE_LOCK_NO_STACK;
  return callerHolds ? CORE_LOCK_HELD : CORE_LOCK_TAKE;
}

CoreLockPlan coreLockRun(const CoreLockOps& ops, void (*fn)()) {
  const bool up = ops.stackUp();
  const CoreLockPlan plan = coreLockPlan(up, up && ops.callerHolds());
  if (!fn) return plan;
  if (plan != CORE_LOCK_TAKE) {
    fn();
    return plan;
  }
  ops.lock();
  fn();
  ops.unlock();
  return plan;
}

bool coreLockRedirectMissing(bool hostnameFetchOk, uint32_t clears) {
  return hostnameFetchOk && clears == 0;
}
