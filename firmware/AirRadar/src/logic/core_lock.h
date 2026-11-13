// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// core_lock.h — run a raw lwIP call under the TCPIP core lock (CLAUDE.md
// rule 42).
//
// The prebuilt libraries have CONFIG_LWIP_TCPIP_CORE_LOCKING=y and
// CONFIG_LWIP_CHECK_THREAD_SAFETY=y, so every raw lwIP function asserts that
// its caller holds the core lock. The socket API takes it by itself; a raw
// call such as dns_clear_cache() does not. arduino-esp32 3.3.10's
// NetworkManager::hostByName() made that call bare from whichever task was
// resolving, and with a lookup still in flight udp_remove() asserted and the
// panel rebooted. net/dns_lock.cpp feeds this the lwIP port's own answers.
//
// Plain C types in and out, so the host suite can check it against a model
// of the port; no lwIP or FreeRTOS include.
#pragma once
#include <stdint.h>

enum CoreLockPlan : uint8_t {
  CORE_LOCK_TAKE,      // lock, call, unlock
  CORE_LOCK_HELD,      // the caller already holds it: call. The lock is a
                       // plain (non-recursive) mutex, so taking it again
                       // would block this task for ever.
  CORE_LOCK_NO_STACK,  // no lwIP thread yet: the lock does not exist and
                       // there is nobody to race. Call.
};

// stackUp: the lwIP thread exists. callerHolds: this task holds the lock.
CoreLockPlan coreLockPlan(bool stackUp, bool callerHolds);

// The port's answers and actions. Each must be non-null.
struct CoreLockOps {
  bool (*stackUp)();
  bool (*callerHolds)();
  void (*lock)();
  void (*unlock)();
};

// Runs fn as coreLockPlan() decides and returns the plan it used. A null fn
// runs nothing and takes no lock.
CoreLockPlan coreLockRun(const CoreLockOps& ops, void (*fn)());

// True when a hostname fetch has succeeded and no DNS cache clear was ever
// counted. hostByName()'s IP-state statics start false, so the first hostname
// lookup of every boot clears the cache; zero clears after one means this
// image's Network library was compiled without build_opt.h's redirect (a
// stale build folder, firmware/BUILD.md) and has RC5's crash.
bool coreLockRedirectMissing(bool hostnameFetchOk, uint32_t clears);
