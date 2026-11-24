// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// RC10 review L-2 and L-3: the loop-side heap check before a network task is
// spawned must count the task's own internal stack and TCB. With RC9's PSRAM
// stacks a spawn cost 368 B and ignoring it was harmless; with internal
// stacks a loop pass that saw 45-58 KB free spawned a task that took 13.2 KB,
// and the task's own tlsTryAcquire() then shed: rule 11's create, find the
// gate shut, destroy cycle.
#include "minitest.h"
#include "logic/tls_policy.h"
#include "config.h"

// What the task itself tests once it exists (state.cpp tlsHeapOk).
static bool taskSideOk(uint32_t freeB, uint32_t largestB) {
  return freeB >= AR_TLS_HEAP_FLOOR && largestB >= AR_TLS_BLOCK_FLOOR;
}

TEST(spawn_heap_task_cost_is_the_stack_and_tcb_blocks) {
  CHECK_EQ((int)AR_NET_TASK_INTERNAL_B, 13168);   // 12,800 + 368, as walked
}

TEST(spawn_heap_counts_the_task_against_both_floors) {
  const uint32_t c = AR_NET_TASK_INTERNAL_B;
  const uint32_t big = 200000;
  // Free: exactly at floor + cost passes, a byte under fails.
  CHECK(tlsSpawnHeapOk(AR_TLS_HEAP_FLOOR + c, big, c));
  CHECK(!tlsSpawnHeapOk(AR_TLS_HEAP_FLOOR + c - 1, big, c));
  // The RC10 band: 45-58 KB free passed the old check and fails now.
  CHECK(!tlsSpawnHeapOk(AR_TLS_HEAP_FLOOR, big, c));
  CHECK(!tlsSpawnHeapOk(AR_TLS_HEAP_FLOOR + c / 2, big, c));
  // Largest block: the stack may come out of it.
  CHECK(tlsSpawnHeapOk(big, AR_TLS_BLOCK_FLOOR + c, c));
  CHECK(!tlsSpawnHeapOk(big, AR_TLS_BLOCK_FLOOR + c - 1, c));
  CHECK(!tlsSpawnHeapOk(big, AR_TLS_BLOCK_FLOOR, c));
  // With no cost it is the task-side test.
  CHECK(tlsSpawnHeapOk(AR_TLS_HEAP_FLOOR, AR_TLS_BLOCK_FLOOR, 0));
  CHECK(!tlsSpawnHeapOk(AR_TLS_HEAP_FLOOR - 1, AR_TLS_BLOCK_FLOOR, 0));
  // No wrap: a huge cost never passes.
  CHECK(!tlsSpawnHeapOk(big, big, 0xFFFFFFF0u));
}

// The property rule 11 asks for, over a grid: whenever loop lets a spawn go,
// the task, which then sees free and the largest block less its own cost,
// passes its own gate. (Worst case for the largest block: the stack was
// carved out of it.)
TEST(spawn_heap_a_granted_spawn_always_passes_its_own_gate) {
  const uint32_t c = AR_NET_TASK_INTERNAL_B;
  uint32_t granted = 0, shedAfter = 0, oldWouldShed = 0;
  for (uint32_t f = 30000; f <= 90000; f += 250)
    for (uint32_t l = 10000; l <= f && l <= 70000; l += 250) {
      const bool oldOk = taskSideOk(f, l);
      const bool afterOk = taskSideOk(f - c, l >= c ? l - c : 0);
      if (oldOk && !afterOk) oldWouldShed++;
      if (!tlsSpawnHeapOk(f, l, c)) continue;
      granted++;
      if (!afterOk) shedAfter++;
    }
  CHECK(granted > 1000);
  CHECK(oldWouldShed > 0);   // the old check really let these through
  CHECK_EQ(shedAfter, 0u);
}

// RC10 review round 2, R2-L2: loop-side refusals counted once per episode.
static HeapShutEpisodes freshEp() { return HeapShutEpisodes{false, 0, 0, false}; }

TEST(heap_shut_counts_an_episode_once_however_often_it_is_asked) {
  HeapShutEpisodes e = freshEp();
  CHECK(heapShutNote(e, true, 100));
  CHECK_EQ(e.total, 0u);
  // The map's prefetch asks every pass: a thousand shut asks are one episode.
  for (uint32_t t = 200; t < 200 + 1000 * 4; t += 4) CHECK(!heapShutNote(e, false, t));
  CHECK_EQ(e.total, 1u);
  CHECK(e.shut);
}

TEST(heap_shut_episode_ends_only_after_the_hold) {
  HeapShutEpisodes e = freshEp();
  heapShutNote(e, false, 1000);
  CHECK_EQ(e.total, 1u);
  // Open asks inside the hold do not end it; a route retrying every 3-4 s
  // against a heap at the floor stays one episode. (Round 3: the times are
  // now monotonic; the round 2 sequence went back from 5,999 to 4,000.)
  heapShutNote(e, false, 4000);
  CHECK(heapShutNote(e, true, 4000 + AR_NET_HEAP_SHUT_HOLD_MS - 1));
  CHECK(e.shut);
  heapShutNote(e, false, 4000 + AR_NET_HEAP_SHUT_HOLD_MS - 1);
  heapShutNote(e, true, 11000);
  heapShutNote(e, false, 13000);
  CHECK_EQ(e.total, 1u);
  // Open a full hold after the last shut verdict: the episode ends, and the
  // next shut verdict is a second one.
  CHECK(heapShutNote(e, true, 13000 + AR_NET_HEAP_SHUT_HOLD_MS));
  CHECK(!e.shut);
  CHECK_EQ(e.total, 1u);
  CHECK(!heapShutNote(e, false, 20000));
  CHECK_EQ(e.total, 2u);
}

TEST(heap_shut_is_bounded_by_the_hold_and_survives_the_wrap) {
  // Worst case: the verdict flips every pass for an hour. At most one
  // episode per hold, not one per ask.
  HeapShutEpisodes e = freshEp();
  uint32_t asks = 0;
  for (uint32_t t = 0; t < 3600u * 1000u; t += 5, asks++) heapShutNote(e, (asks & 1) != 0, t);
  CHECK(e.total >= 1u);
  CHECK(e.total <= 3600u * 1000u / AR_NET_HEAP_SHUT_HOLD_MS + 1u);
  CHECK(asks > 100u * e.total);
  // Across the millis() wrap the hold still measures elapsed time.
  HeapShutEpisodes w = freshEp();
  heapShutNote(w, false, 0xFFFFFF00u);
  CHECK(heapShutNote(w, true, 0xFFFFFF00u + 100u));   // wrapped, 100 ms on
  CHECK(w.shut);
  heapShutNote(w, true, 0xFFFFFF00u + AR_NET_HEAP_SHUT_HOLD_MS);
  CHECK(!w.shut);
  heapShutNote(w, false, 0xFFFFFF00u + AR_NET_HEAP_SHUT_HOLD_MS + 1u);
  CHECK_EQ(w.total, 2u);
}

// Round 3, I-R3-3 and R3-L1: a shortage that lasts is not one healthy-looking
// count, and the gauge says whether the heap check is shut now.
TEST(heap_shut_a_lasting_shortage_counts_again_after_each_hold) {
  HeapShutEpisodes e = freshEp();
  // The route walk asks every 9 s and every ask is refused, for 10 minutes:
  // no open verdict ever ends the episode, but each refusal a full hold
  // after the last one begins a new one.
  uint32_t asks = 0;
  for (uint32_t t = 1000; t <= 1000 + 600000; t += 9000, asks++) heapShutNote(e, false, t);
  CHECK_EQ(e.total, asks);
  CHECK(e.total >= 60u);
  // Exactly at the hold it counts; a millisecond short it does not.
  HeapShutEpisodes h = freshEp();
  heapShutNote(h, false, 0);
  heapShutNote(h, false, AR_NET_HEAP_SHUT_HOLD_MS - 1);
  CHECK_EQ(h.total, 1u);
  heapShutNote(h, false, 2 * AR_NET_HEAP_SHUT_HOLD_MS - 1);
  CHECK_EQ(h.total, 2u);
}

TEST(heap_shut_gauge_is_the_latest_verdict) {
  HeapShutEpisodes e = freshEp();
  CHECK(!e.lastShut);                 // boot: nothing refused yet
  heapShutNote(e, false, 100);
  CHECK(e.lastShut);
  heapShutNote(e, true, 200);         // inside the hold: the episode stays
  CHECK(e.shut);
  CHECK(!e.lastShut);                 // ...but the check is open now
  heapShutNote(e, false, 300);
  CHECK(e.lastShut);
  heapShutNote(e, true, 300 + AR_NET_HEAP_SHUT_HOLD_MS);
  CHECK(!e.lastShut);
  CHECK(!e.shut);
}
