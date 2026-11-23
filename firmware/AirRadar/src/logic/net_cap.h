// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// net_cap.h — how many network tasks may be alive at once, and whose turn it
// is (rule 45).
//
// The heap-dip diagnostic's deepest drop (RC8, 106 KB) was the feeder, a
// route TLS session and the ISS task at once: three task stacks and three
// sets of connection blocks. So at most the feeder plus AR_NET_OPTIONAL_MAX
// (one) of route, wx, iss, logo and mapfetch are alive at once, a parked
// task not yet reaped included (logic/net_reap). The feeder is never
// deferred: the aircraft are the product.
//
// Asked in loop context before the spawn, beside tlsGateOpen() (rule 11), so
// a deferred spawn costs no task and no RAM. A deferred spawn is not an
// answer: the caller marks nothing tried and asks again (on its next pass,
// or after AR_NET_DEFER_RETRY_MS).
//
// Fairness: the optional slot goes to the OLDEST live want. A kind that was
// deferred keeps its place while it keeps asking (within AR_NET_WANT_TTL_MS
// of its last ask), and any kind that asks while an older want is live is
// deferred behind it, even when the slot is free. A new want is always
// younger than every live one, so a kind can wait only behind wants that
// were already queued when it arrived; each of those leaves the queue when
// it is granted or stops asking. ISS every 15 s therefore cannot starve
// routes, whatever order loop() asks in. Ties (two wants begun in the same
// millisecond) go to the lower kind.
#pragma once
#include <stdint.h>
#include "../config.h"
#include "net_kind.h"

struct NetCap {
  bool     wanting[NK_COUNT];
  uint32_t wantSinceMs[NK_COUNT];   // when the want began: its place in the queue
  uint32_t wantSeenMs[NK_COUNT];    // its last ask
  uint32_t deferredTotal;           // spawns deferred at least once: one per want
};

enum NetCapVerdict : uint8_t {
  NCAP_GRANT,                       // spawn now
  NCAP_DEFER,                       // the cap or an older want: ask again later
  NCAP_KIND_BUSY,                   // a task of this kind still exists (not counted)
};

void netCapInit(NetCap& c);
// aliveMask: netReapAliveMask(). reliefMask: netReapReliefMask(), the alive
// kinds that no longer count against the cap (reported stuck); they stay
// busy for their own kind. A grant reserves nothing: the caller spawns in the
// same loop pass, or not at all (its own TLS gate shut, say), and the next
// ask sees whatever it did.
NetCapVerdict netCapAsk(NetCap& c, NetKind k, uint8_t aliveMask, uint32_t nowMs,
                        uint8_t reliefMask = 0);
