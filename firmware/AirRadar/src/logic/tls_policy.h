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

// R2-C5: the feed's cloud pass found the slot busy. Make the holder yield
// now, or skip this poll? deferredInARow: polls already skipped for a busy
// slot since the last one that ran.
bool tlsFeedShouldPreempt(uint8_t deferredInARow);
