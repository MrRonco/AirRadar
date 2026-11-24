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

// RC10 review round 2, R2-L2: the loop-side refusals above happen before any
// task exists, so airradar_tls_shed never sees them. This counts them once
// per episode of a shut heap gate (airradar_net_spawn_heap_shut_total), so a
// heap that stays short shows on /metrics and a per-pass asker cannot make
// the count explode. loop() context only: the one caller is netSpawnHeapOk().
struct HeapShutEpisodes {
  bool shut;           // inside an episode
  uint32_t lastShutMs; // millis() of the episode's latest shut verdict
  uint32_t total;      // episodes begun since boot
  bool lastShut;       // the latest verdict was shut: airradar_net_spawn_heap_shut
                       // (round 3, R3-L1: a lasting shortage reads 1, not a
                       // healthy-looking total of 1)
};
// Note one heap verdict at nowMs and return it unchanged. A shut verdict
// begins and counts an episode when none is open, or when the last shut
// verdict is AR_NET_HEAP_SHUT_HOLD_MS or more ago (round 3, I-R3-3: a
// shortage that lasts is counted again at most once per hold, instead of
// folding forever into one). An open episode ends at the first open
// verdict made a full hold after its last shut one; the open verdicts in
// between need not be continuous. All differences are unsigned: wrap-safe.
bool heapShutNote(HeapShutEpisodes& e, bool ok, uint32_t nowMs);

// R2-C5: the feed's cloud pass found the slot busy. Make the holder yield
// now, or skip this poll? deferredInARow: polls already skipped for a busy
// slot since the last one that ran.
bool tlsFeedShouldPreempt(uint8_t deferredInARow);
