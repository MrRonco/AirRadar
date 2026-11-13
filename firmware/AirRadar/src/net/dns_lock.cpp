// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// dns_lock.cpp — the core's DNS cache clear, run under the TCPIP core lock
// (CLAUDE.md rule 42).
//
// arduino-esp32 3.3.10, NetworkManager::hostByName() (NetworkManager.cpp:80-86)
// keeps the last IPv4/IPv6 state in two function statics and, when either
// differs, calls lwIP's dns_clear_cache() from the resolving task with no
// LOCK_TCPIP_CORE(). With a lookup still in flight, dns_call_found() frees its
// UDP pcb, udp_remove() asserts "Required to lock TCPIP core functionality!"
// and the panel reboots: RC5, first run, the reconnect after a wrong network.
//
// build_opt.h carries -Ddns_clear_cache=ar_dns_clear_cache_locked. The Network
// library is compiled from source with every sketch build and reads
// build_opt.h like the sketch does, so its one call lands here instead. That
// reaches the arduino-cli command, the Arduino IDE and tools/release-build.sh
// alike, none of which can otherwise pass a linker flag in all three.
// Nothing else in the image calls dns_clear_cache() (no prebuilt archive
// references it, and lwIP never calls it itself); tests/release/
// dns-clear-locked.sh proves it on the linked ELF.
#include <lwip/tcpip.h>
#include <lwip/dns.h>
#include "../logic/core_lock.h"

#ifndef dns_clear_cache
#error "build_opt.h must carry -Ddns_clear_cache=ar_dns_clear_cache_locked beside AirRadar.ino (CLAUDE.md rule 42)"
#endif
#define AR_DNS_STR2(x) #x
#define AR_DNS_STR(x) AR_DNS_STR2(x)
static constexpr bool arDnsStrEq(const char* a, const char* b) {
  return *a == *b && (*a == '\0' || arDnsStrEq(a + 1, b + 1));
}
static_assert(arDnsStrEq(AR_DNS_STR(dns_clear_cache), "ar_dns_clear_cache_locked"),
              "build_opt.h must redirect dns_clear_cache to ar_dns_clear_cache_locked");
#if !LWIP_TCPIP_CORE_LOCKING
#error "the core's lwIP has no TCPIP core lock: this wrapper must post to the lwIP thread instead"
#endif

// lwIP's own function (liblwip.a, dns.c). The macro is undone only here.
#undef dns_clear_cache
extern "C" void dns_clear_cache(void);

// The lwIP port's answers (sys_arch.c, read from the shipped liblwip.a):
// QUERY_HOLDER is true before the lwIP thread exists and then means "this task
// holds the lock"; the lock is a plain mutex, so it must never be taken twice.
static bool portStackUp() { return sys_thread_tcpip(LWIP_CORE_IS_TCPIP_INITIALIZED); }
static bool portCallerHolds() { return sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER); }
static void portLock() { LOCK_TCPIP_CORE(); }
static void portUnlock() { UNLOCK_TCPIP_CORE(); }

// The bare call, named so tests/release/dns-clear-locked.sh can tell it from
// any other caller: it must be the only function that calls dns_clear_cache(),
// and ar_dns_clear_cache_locked() the only one that reaches it. Never call it
// directly.
extern "C" void ar_dns_clear_cache_bare(void);
extern "C" void ar_dns_clear_cache_bare(void) { dns_clear_cache(); }

extern "C" void ar_dns_clear_cache_locked(void) {
  static const CoreLockOps kOps = {portStackUp, portCallerHolds, portLock, portUnlock};
  coreLockRun(kOps, ar_dns_clear_cache_bare);
}
