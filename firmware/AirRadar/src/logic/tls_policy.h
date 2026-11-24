// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// tls_policy.h — who gets the single TLS slot (security review C8).
//
// The map task held the slot across all 15 tile fetches (5-15 s normally,
// minutes in the bad case, five times per boot for the ranges), and the
// aircraft feed's essential=true only ever bypassed the heap floor: on a
// cloud-only unit every map fetch cost the feed its poll. Now an essential
// caller that finds the slot busy raises "yield wanted"; the holder checks it
// between tiles and lets go, and no optional caller may take the slot while
// an essential one is waiting.
#pragma once
#include <stdint.h>

enum TlsDecision : uint8_t { TLS_GRANT, TLS_DENY_BUSY, TLS_DENY_YIELD, TLS_DENY_HEAP };

// busy: the slot is held. yieldWanted: an essential caller is waiting.
// heapOk: internal heap is above the floor (ignored for essential callers).
TlsDecision tlsDecide(bool busy, bool yieldWanted, bool essential, bool heapOk);

// Loop context, before a spawn (rule 11; RC10 review L-2 and L-3): would the
// heap still pass the optional-TLS floors once a task of `taskCost` bytes
// (AR_NET_TASK_INTERNAL_B) has been created? freeB and largestB are internal
// free bytes and the largest free block now. Both floors take the cost: the
// stack may be carved out of the largest block. With taskCost 0 this is the
// task-side test itself.
bool tlsSpawnHeapOk(uint32_t freeB, uint32_t largestB, uint32_t taskCost);

// R2-C5: the feed's cloud pass found the slot busy. Make the holder yield
// now, or skip this poll? deferredInARow: polls already skipped for a busy
// slot since the last one that ran.
bool tlsFeedShouldPreempt(uint8_t deferredInARow);
