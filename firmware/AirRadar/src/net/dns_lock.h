// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// dns_lock.h — counters from net/dns_lock.cpp (CLAUDE.md rule 42), for
// /metrics. Safe to read from any task.
#pragma once
#include <stdint.h>

// DNS cache clears made by the core's hostByName(), all under the TCPIP core
// lock. Every boot makes at least one, at the first hostname lookup after an
// address arrives, so a device that has resolved anything and still reads 0
// was built without the redirect (a stale library object: firmware/BUILD.md).
uint32_t dnsCacheClears();
// Of those, the clears that ran while another task had a lookup in flight:
// the condition that rebooted RC5. HIL item 28 needs this to rise.
uint32_t dnsCacheClearsPending();
