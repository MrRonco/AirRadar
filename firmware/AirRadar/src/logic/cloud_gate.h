// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_gate.h — when the feeder may try the cloud fallback again.
//
// The cloud is tried only after the local pass sent us there
// (logic/feed_policy), and v7.3.0 then tried it on every poll. While the
// local feeder is down the poll runs at AR_POLL_LOCAL_MS, because
// g_feedIsLocal flips only on a successful apply, so a failing cloud was a
// full TLS handshake every 2 s, holding the single TLS slot against routes,
// weather, logos and the map (HIL 15/22: 426 from adsb.lol, retried for
// ever). A failed attempt now backs the cloud off -- AR_POLL_CLOUD_MS,
// doubling, to AR_CLOUD_BACKOFF_CAP_MS -- while the local feeder is still
// tried on every poll, so recovery to local is as fast as before.
//
// The history is forgotten on a successful cloud apply, and when the local
// feeder answers with a body (OK, or a 200 that could not be used): the
// situation changed, and when it next goes away the cloud is tried at once.
// A local answer that itself sends us to the cloud (unreachable, or not 200)
// does NOT reset it, or a feeder returning 500 would re-open the 2 s loop.
//
// Owned by the feeder task: one exists at a time, so no lock.
#pragma once
#include <stdint.h>
#include "backoff.h"
#include "feed_policy.h"

enum CloudResult : uint8_t {
  CLOUD_OK,          // fetched and applied
  CLOUD_FAILED,      // an attempt was made (or could not be formed) and failed
  CLOUD_NOT_TRIED,   // no attempt: the TLS slot was held (R2-C5) or stayed busy
};

struct CloudGate {
  Backoff bo;
};

void cloudGateInit(CloudGate& g);   // AR_POLL_CLOUD_MS .. AR_CLOUD_BACKOFF_CAP_MS
// After the local pass: true when the cloud should be tried now. Resets the
// history first when the local feeder answered (see above).
bool cloudGateAfterLocal(CloudGate& g, FeedOutcome local, uint32_t nowMs);
// What the attempt came to, timed from its end.
void cloudGateResult(CloudGate& g, CloudResult r, uint32_t nowMs);
// Milliseconds until the next attempt is allowed (0 when it is now).
uint32_t cloudGateWaitMs(const CloudGate& g, uint32_t nowMs);
// Failed attempts in a row since the last reset.
uint16_t cloudGateFails(const CloudGate& g);
