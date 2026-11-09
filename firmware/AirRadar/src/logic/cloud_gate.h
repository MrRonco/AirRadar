// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// cloud_gate.h — when the feeder may try the cloud fallback, and what one
// feeder pass does next (rule 41).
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
// Two kinds of reset, and a floor neither of them moves:
//   - The EXPONENT is forgotten on a successful cloud apply, when the local
//     feeder answers with a body (OK, or a 200 that could not be used), on a
//     user action (feederKick(): feeder URL, range, location, a Wi-Fi join)
//     and while Wi-Fi is down: the situation changed, so the next failure
//     waits AR_POLL_CLOUD_MS again. A local answer that itself sends us to
//     the cloud (unreachable, or not 200) does NOT reset it, or a feeder
//     returning 500 would re-open the 2 s loop.
//   - The FLOOR: no cloud attempt starts less than AR_CLOUD_MIN_GAP_MS after
//     the end of the last FAILED one, whatever reset in between (review M1:
//     a flapping or hostile LAN host answering every other poll used to
//     reset the gate each time and bring back an attempt every ~4 s). After
//     a success there is no floor: the poll cadence spaces attempts, and a
//     floor timed from the end would halve a working cloud's cadence.
//
// Owned by the feeder task: one exists at a time, so no lock. failuresTotal
// and lastFail are read from loop context (/metrics) as single aligned words.
#pragma once
#include <stdint.h>
#include "backoff.h"
#include "feed_policy.h"

enum CloudResult : uint8_t {
  CLOUD_OK,          // fetched and applied
  CLOUD_FAILED,      // an attempt was made and failed (CloudFail says how)
  CLOUD_NOT_TRIED,   // no attempt: the TLS slot was held or stayed busy (R2-C5),
                     // or the query could not be formed (no network was used)
};

// Why a cloud attempt failed: airradar_cloud_last_failure{reason=...}.
enum CloudFail : uint8_t {
  CF_NONE,
  CF_TRANSPORT,        // no HTTP status: DNS, connect, TLS, timeout, header deadline
  CF_HTTP_STATUS,      // a status other than 200 (adsb.lol's 426 was this)
  CF_FRAMING_REFUSED,  // a 200 whose framing we do not read (logic/http_body)
  CF_BODY_FRAMING,     // the chunked framing broke, or the body ended short
  CF_BODY_BUDGET,      // the body overran its deadline or its byte cap
  CF_PARSE,            // the body was framed but not a usable feed
};
const char* cloudFailName(CloudFail f);
// The class of a failed attempt from what tryCloud saw: the HTTP code (< 0
// for a transport error), whether the framing was refused, whether the body
// client failed, whether the body budget cut it off, and the parse result.
// The first fault in that order wins: a broken frame or a cut-off body is
// what made the parse fail, not a second fault. A 200 that parsed is
// CF_NONE whatever came after: fetchParse has already applied it.
CloudFail cloudFailClass(int httpCode, bool framingRefused, bool bodyFailed, bool bodyCut,
                         FeedParseErr perr);

struct CloudGate {
  Backoff  bo;
  uint32_t lastFailEndMs;   // valid while floorArmed
  uint32_t kickSeq;         // the last feederKick() sequence this gate saw
  uint32_t failuresTotal;   // airradar_cloud_failures_total
  uint8_t  lastFail;        // CloudFail
  bool     floorArmed;
  bool     urlRefusedLogged; // the refusal since urlRefusedSeq has been logged
  uint32_t urlRefusedSeq;    // the kick sequence it was logged under
};

CloudGate cloudGateMake();          // AR_POLL_CLOUD_MS .. AR_CLOUD_BACKOFF_CAP_MS

// What one feeder pass does after the local attempt.
enum CloudPass : uint8_t {
  CPASS_LOCAL_OK,     // the local feed was applied: done
  CPASS_TRY_CLOUD,    // the local feeder is not there and the gate is open
  CPASS_FAIL,         // post a failure: the feeder answered badly, or the gate is shut
};

// Start of a pass, before the local attempt. false: Wi-Fi is down, post a
// failure and stop. Resets the exponent (not the floor) when Wi-Fi is down
// or when kickSeq differs from the last one seen.
bool cloudPassBegin(CloudGate& g, bool wifiUp, uint32_t kickSeq, uint32_t nowMs);
// After the local attempt: the next step, resetting the exponent first when
// the local feeder answered with a body.
CloudPass cloudPassPlan(CloudGate& g, FeedOutcome local, uint32_t nowMs);
// What the attempt came to, timed from its end. The ONE place a cloud
// failure is counted (rule 18).
void cloudGateResult(CloudGate& g, CloudResult r, CloudFail why, uint32_t nowMs);

// Milliseconds until an attempt is allowed (0 when it is now): the larger of
// the backoff and the floor.
uint32_t cloudGateWaitMs(const CloudGate& g, uint32_t nowMs);

// Security L7: a cloud query that cannot be formed (coordinates off the
// globe, a URL too long) is found before the TLS slot is taken, and is not
// an attempt. formed: whether it could be. True when the refusal should be
// logged: the first one, and the first after a user action (kickSeq) or
// after a query that could be formed -- not one line every poll. Moves
// nothing else.
bool cloudGateNoteUrl(CloudGate& g, bool formed, uint32_t kickSeq);
uint16_t cloudGateFails(const CloudGate& g);   // failed attempts in a row
