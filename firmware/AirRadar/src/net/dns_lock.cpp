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
// build_opt.h carries two redirects, and the Network library (compiled from
// source with every sketch build, reading build_opt.h like the sketch does)
// picks both up:
//   -Ddns_clear_cache=ar_dns_clear_cache_locked     the fix
//   -Dlwip_getaddrinfo=ar_lwip_getaddrinfo_counted  evidence for HIL item 28:
//       how many lookups were in flight in other tasks at each clear
// Nothing else in the image calls dns_clear_cache() (no prebuilt archive
// references it, and lwIP never calls it itself).
//
// The compile-time checks below see only THIS file. A Network library object
// compiled before build_opt.h changed is not rebuilt by arduino-cli, and would
// still call dns_clear_cache() bare; only tests/release/dns-clear-locked.sh,
// on the linked ELF, can see that (firmware/BUILD.md). It also reads this
// file's glue from the disassembly, which is why the port functions, the
// table and the helpers carry fixed C names, and why the port functions, the
// bare helper and the wrapper must stay straight-line code: no if, no ?:, no
// loop. Anything conditional belongs in ar_dns_note_clear().
// tests/release/test_dns_clear_locked.sh is that check's own test.
#include <Arduino.h>
#include <atomic>
#include <lwip/tcpip.h>
#include <lwip/dns.h>
#include <lwip/netdb.h>
#include "../logic/core_lock.h"
#include "dns_lock.h"

#ifndef dns_clear_cache
#error "build_opt.h must carry -Ddns_clear_cache=ar_dns_clear_cache_locked beside AirRadar.ino (CLAUDE.md rule 42)"
#endif
#ifndef lwip_getaddrinfo
#error "build_opt.h must carry -Dlwip_getaddrinfo=ar_lwip_getaddrinfo_counted beside AirRadar.ino (CLAUDE.md rule 42)"
#endif
#define AR_DNS_STR2(x) #x
#define AR_DNS_STR(x) AR_DNS_STR2(x)
static constexpr bool arDnsStrEq(const char* a, const char* b) {
  return *a == *b && (*a == '\0' || arDnsStrEq(a + 1, b + 1));
}
static_assert(arDnsStrEq(AR_DNS_STR(dns_clear_cache), "ar_dns_clear_cache_locked"),
              "build_opt.h must redirect dns_clear_cache to ar_dns_clear_cache_locked");
static_assert(arDnsStrEq(AR_DNS_STR(lwip_getaddrinfo), "ar_lwip_getaddrinfo_counted"),
              "build_opt.h must redirect lwip_getaddrinfo to ar_lwip_getaddrinfo_counted");
#if !LWIP_TCPIP_CORE_LOCKING
#error "the core's lwIP has no TCPIP core lock: this wrapper must post to the lwIP thread instead"
#endif

// lwIP's own functions (liblwip.a). The macros are undone only here.
#undef dns_clear_cache
#undef lwip_getaddrinfo
extern "C" void dns_clear_cache(void);
extern "C" int lwip_getaddrinfo(const char* nodename, const char* servname,
                                const struct addrinfo* hints, struct addrinfo** res);

// The lwIP port's answers and actions (sys_arch.c, read from the shipped
// liblwip.a): QUERY_HOLDER is true before the lwIP thread exists and then
// means "this task holds the lock"; the lock is a plain mutex, so it must
// never be taken twice. tests/release/dns-clear-locked.sh checks each body.
extern "C" {
bool ar_core_lock_stack_up(void) { return sys_thread_tcpip(LWIP_CORE_IS_TCPIP_INITIALIZED); }
bool ar_core_lock_caller_holds(void) { return sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER); }
void ar_core_lock_take(void) { LOCK_TCPIP_CORE(); }
void ar_core_lock_give(void) { UNLOCK_TCPIP_CORE(); }
extern const CoreLockOps ar_core_lock_ops;
const CoreLockOps ar_core_lock_ops = {ar_core_lock_stack_up, ar_core_lock_caller_holds,
                                      ar_core_lock_take, ar_core_lock_give};

// The bare call. It must be the only function that calls dns_clear_cache(),
// and ar_dns_clear_cache_locked() the only one that reaches it. Never call it
// directly.
void ar_dns_clear_cache_bare(void);
void ar_dns_clear_cache_bare(void) { dns_clear_cache(); }
}

static std::atomic<uint32_t> s_lookupsInFlight{0};
static std::atomic<uint32_t> s_clears{0};
static std::atomic<uint32_t> s_clearsPending{0};

// Counts and logs one clear. Its own function, never inlined, so that the
// wrapper below stays straight-line code: the ELF check requires the wrapper,
// the bare helper and the four port functions to have no branch at all, which
// is what lets it read every path through them (rule 42).
extern "C" __attribute__((noinline)) void ar_dns_note_clear(uint32_t inFlight) {
  const uint32_t n = s_clears.fetch_add(1) + 1;
  if (inFlight) s_clearsPending.fetch_add(1);
  Serial.printf("[dns] cache cleared under the core lock (#%lu, %lu lookup(s) in flight)\n",
                (unsigned long)n, (unsigned long)inFlight);
}

extern "C" void ar_dns_clear_cache_locked(void) {
  // Lookups other tasks have in flight right now (the clearing task is not
  // inside getaddrinfo yet). Each one is waiting on a DNS entry that the
  // clear is about to fail: the RC5 precondition, made visible.
  const uint32_t inFlight = s_lookupsInFlight.load();
  coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare);
  ar_dns_note_clear(inFlight);
}

extern "C" int ar_lwip_getaddrinfo_counted(const char* nodename, const char* servname,
                                           const struct addrinfo* hints, struct addrinfo** res) {
  s_lookupsInFlight.fetch_add(1);
  const int err = lwip_getaddrinfo(nodename, servname, hints, res);
  s_lookupsInFlight.fetch_sub(1);
  return err;
}

uint32_t dnsCacheClears() { return s_clears.load(); }
uint32_t dnsCacheClearsPending() { return s_clearsPending.load(); }

static bool s_redirectMissing = false;
void dnsRedirectWatch(bool hostnameFetchOk) {
  if (s_redirectMissing || !coreLockRedirectMissing(hostnameFetchOk, dnsCacheClears())) return;
  s_redirectMissing = true;
  Serial.println("[dns] WARNING: a hostname fetch succeeded but no DNS cache clear was ever "
                 "counted. This image's Network library missed build_opt.h's rule 42 redirect "
                 "(a stale build folder: firmware/BUILD.md) and can reboot on a Wi-Fi rejoin.");
}
bool dnsRedirectMissing() { return s_redirectMissing; }
