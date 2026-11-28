// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// dns_lock.h — counters from net/dns_lock.cpp (CLAUDE.md rule 42), for
// /metrics. Safe to read from any task.
#pragma once
#include <stdint.h>

// DNS cache clears made by the core's hostByName(), all under the TCPIP core
// lock. Every boot makes at least one, at the first hostname lookup after an
// address arrives, so a device that has resolved anything and still reads 0
// was built without the redirect (a stale library object: firmware/BUILD.md);
// dnsRedirectWatch() turns that into a warning.
uint32_t dnsCacheClears();
// Of those, the clears that ran while another task had a lookup in flight
// through the Network library: the condition that rebooted RC5, and the one
// HIL item 28 needs to see rise. An indicator, not a bound: a lookup counted
// here may already be past its DNS stage, and lookups made elsewhere (SNTP in
// the lwIP thread, esp-mqtt, anything in a prebuilt archive) are not counted.
uint32_t dnsCacheClearsPending();

// Loop context. hostnameFetchOk: something fetched by hostname has arrived
// (the weather). Latches, and prints one serial warning, when that happened
// with no clear ever counted: a stale build (logic/core_lock.h).
void dnsRedirectWatch(bool hostnameFetchOk);
bool dnsRedirectMissing();
