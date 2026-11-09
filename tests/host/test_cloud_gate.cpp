// Host tests for logic/cloud_gate: when the cloud fallback is tried, and
// what one feeder pass does next (HIL 15/22, rule 41).
#include <vector>
#include "minitest.h"
#include "config.h"
#include "logic/cloud_gate.h"

namespace {
const uint32_t kBase = AR_POLL_CLOUD_MS;
const uint32_t kCap = AR_CLOUD_BACKOFF_CAP_MS;
const uint32_t kFloor = AR_CLOUD_MIN_GAP_MS;

// One feeder pass as fetchAircraft() runs it: begin, the local outcome, and,
// when the plan says so, a cloud attempt that fails cloudMs later. Returns
// whether the cloud was attempted.
bool pass(CloudGate& g, uint32_t now, FeedOutcome local, uint32_t cloudMs = 1200,
          uint32_t kickSeq = 0, CloudResult r = CLOUD_FAILED) {
  if (!cloudPassBegin(g, true, kickSeq, now)) return false;
  if (cloudPassPlan(g, local, now) != CPASS_TRY_CLOUD) return false;
  cloudGateResult(g, r, r == CLOUD_FAILED ? CF_HTTP_STATUS : CF_NONE, now + cloudMs);
  return true;
}

// The feeder with its local feeder gone: a poll every AR_POLL_LOCAL_MS, the
// local pass failing in localMs, and every cloud attempt failing after
// cloudMs. Returns the start time of every cloud attempt in [t0, t0 + span).
std::vector<uint32_t> simulate(CloudGate& g, uint32_t t0, uint32_t span, uint32_t localMs,
                               uint32_t cloudMs) {
  std::vector<uint32_t> at;
  for (uint32_t t = 0; t < span; t += AR_POLL_LOCAL_MS) {
    const uint32_t now = t0 + t + localMs;
    if (pass(g, now, FEED_UNREACHABLE, cloudMs)) at.push_back(now);
  }
  return at;
}

// The wait the i-th failure (from 1) imposes: kBase doubled i-1 times, capped.
uint32_t step(size_t i) {
  uint64_t w = kBase;
  for (size_t k = 1; k < i && w < kCap; k++) w *= 2;
  return w > kCap ? kCap : (uint32_t)w;
}

// Seven failures from a fresh gate, all ending at `t`: the next wait is the cap.
void failToTheCap(CloudGate& g, uint32_t t) {
  for (int i = 0; i < 7; i++) cloudGateResult(g, CLOUD_FAILED, CF_TRANSPORT, t);
}
}  // namespace

TEST(cloud_gate_constants) {
  CHECK_EQ(kBase, 8000u);
  CHECK_EQ(kCap, 300000u);
  CHECK_EQ(kFloor, kBase);              // never more often than a working cloud
  CHECK(kCap >= kBase);
  CHECK(AR_POLL_LOCAL_MS < kBase);
  CHECK(kFloor > 2u * AR_POLL_LOCAL_MS); // wider than one flap (a body, then a miss)
}

TEST(cloud_gate_fresh_gate_follows_the_local_outcome) {
  CloudGate g = cloudGateMake();
  CHECK(cloudPassBegin(g, true, 0, 0));
  // Only a local feeder that is not there (or refused) sends us to the cloud.
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 0), (int)CPASS_TRY_CLOUD);
  CHECK_EQ((int)cloudPassPlan(g, FEED_HTTP_ERROR, 0), (int)CPASS_TRY_CLOUD);
  CHECK_EQ((int)cloudPassPlan(g, FEED_OK, 0), (int)CPASS_LOCAL_OK);
  CHECK_EQ((int)cloudPassPlan(g, FEED_BAD_BODY, 0), (int)CPASS_FAIL);
  CHECK_EQ((int)cloudPassPlan(g, FEED_NOT_A_FEED, 0), (int)CPASS_FAIL);
  CHECK_EQ(cloudGateWaitMs(g, 0), 0u);
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK_EQ(g.failuresTotal, 0u);
  CHECK_EQ((int)g.lastFail, (int)CF_NONE);
}

// The wait after each failure: 8, 16, 32, 64, 128, 256 s, then 300 s for good.
TEST(cloud_gate_doubles_from_the_cloud_cadence_to_the_cap) {
  CloudGate g = cloudGateMake();
  const uint32_t want[] = {8000, 16000, 32000, 64000, 128000, 256000, 300000, 300000, 300000};
  uint32_t t = 1000;
  for (uint32_t w : want) {
    CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, t), (int)CPASS_TRY_CLOUD);
    cloudGateResult(g, CLOUD_FAILED, CF_HTTP_STATUS, t);
    CHECK_EQ(cloudGateWaitMs(g, t), w);
    CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, t + w - 1), (int)CPASS_FAIL);
    CHECK_EQ(cloudGateWaitMs(g, t + w - 1), 1u);
    t += w;
    CHECK_EQ(cloudGateWaitMs(g, t), 0u);
  }
  CHECK_EQ((int)cloudGateFails(g), 9);
  CHECK_EQ(g.failuresTotal, 9u);
}

// What HIL 15 observes: the first 10 min of a failing cloud with the local
// feeder gone, polled at 2 s. v7.3.0 made 300 attempts here.
TEST(cloud_gate_first_ten_minutes_and_an_hour_at_the_cap) {
  CloudGate g = cloudGateMake();
  const std::vector<uint32_t> at = simulate(g, 5000, 600000, 30, 1200);
  CHECK_EQ(at.size(), (size_t)7);
  CHECK_EQ(at[0], 5030u);                        // the first poll goes straight to the cloud
  for (size_t i = 1; i < at.size(); i++) {
    const uint32_t gap = at[i] - at[i - 1];
    CHECK(gap >= step(i));                        // the wait that attempt waited out
    CHECK(gap <= step(i) + 1200 + AR_POLL_LOCAL_MS); // late by at most the attempt + a poll
  }
  // A further hour, all at the cap: 12 attempts, each at least 5 min apart.
  const std::vector<uint32_t> hr = simulate(g, 605000, 3600000, 30, 1200);
  CHECK(hr.size() >= 11 && hr.size() <= 12);
  for (size_t i = 1; i < hr.size(); i++) CHECK(hr[i] - hr[i - 1] >= kCap);
}

// After a success there is no floor: the poll cadence spaces attempts, and a
// floor timed from the attempt's end would halve a working cloud's cadence.
TEST(cloud_gate_success_resets_and_leaves_no_floor) {
  CloudGate g = cloudGateMake();
  uint32_t t = 0;
  for (int i = 0; i < 5; i++) {
    cloudGateResult(g, CLOUD_FAILED, CF_TRANSPORT, t);
    t += cloudGateWaitMs(g, t);
  }
  CHECK_EQ((int)cloudGateFails(g), 5);
  CHECK(pass(g, t, FEED_UNREACHABLE, 900, 0, CLOUD_OK));
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK_EQ(cloudGateWaitMs(g, t + 900), 0u);
  // The next cloud-cadence poll starts 8 s after the last one STARTED, i.e.
  // 7.1 s after it ended: it must run.
  CHECK(pass(g, t + kBase, FEED_UNREACHABLE, 900, 0, CLOUD_OK));
  CHECK(pass(g, t + 2 * kBase, FEED_UNREACHABLE, 1000));   // and this one fails
  CHECK_EQ(cloudGateWaitMs(g, t + 2 * kBase + 1000), kBase); // the schedule restarts
  CHECK_EQ(g.failuresTotal, 6u);                            // a counter: never reset
}

// The local feeder came back (answered with a body): the exponent goes, so
// when it next disappears the cloud waits AR_POLL_CLOUD_MS, not the cap --
// but the floor still runs from the last failure.
TEST(cloud_gate_local_recovery_resets_the_exponent_not_the_floor) {
  const FeedOutcome answered[] = {FEED_OK, FEED_BAD_BODY, FEED_NOT_A_FEED};
  for (FeedOutcome o : answered) {
    CloudGate g = cloudGateMake();
    failToTheCap(g, 10000);
    CHECK_EQ(cloudGateWaitMs(g, 10000), kCap);
    CHECK(cloudPassPlan(g, o, 12000) != CPASS_TRY_CLOUD);
    CHECK_EQ((int)cloudGateFails(g), 0);
    CHECK_EQ(cloudGateWaitMs(g, 12000), kFloor - 2000);         // only the floor is left
    CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 14000), (int)CPASS_FAIL);
    CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 10000 + kFloor - 1), (int)CPASS_FAIL);
    CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 10000 + kFloor), (int)CPASS_TRY_CLOUD);
    cloudGateResult(g, CLOUD_FAILED, CF_HTTP_STATUS, 19000);
    CHECK_EQ(cloudGateWaitMs(g, 19000), kBase);
  }
}

// Review M1. A LAN host that answers with a body on every other poll and is
// unreachable on the others reset the gate each time and brought a cloud
// handshake back every ~4 s. Every alternation, every phase: no two attempts
// closer than the floor, measured from the end of the failed one.
TEST(cloud_gate_a_flapping_local_feeder_never_beats_the_floor) {
  const FeedOutcome bodies[] = {FEED_OK, FEED_BAD_BODY, FEED_NOT_A_FEED};
  const FeedOutcome misses[] = {FEED_UNREACHABLE, FEED_HTTP_ERROR};
  const uint32_t cloudMs[] = {0, 300, 1200, 7000};
  for (FeedOutcome b : bodies)
    for (FeedOutcome m : misses)
      for (uint32_t cm : cloudMs)
        for (uint32_t period = 2; period <= 4; period++) {   // body every 2nd, 3rd, 4th poll
          CloudGate g = cloudGateMake();
          std::vector<uint32_t> at;
          uint32_t t = 1000;
          for (int i = 0; i < 300; i++, t += AR_POLL_LOCAL_MS) {
            const FeedOutcome o = (i % period == 0) ? b : m;
            if (pass(g, t, o, cm)) at.push_back(t);
            if (!at.empty() && at.back() == t) t += cm;   // the attempt took its time
          }
          CHECK(at.size() >= 2);
          for (size_t i = 1; i < at.size(); i++) CHECK(at[i] - (at[i - 1] + cm) >= kFloor);
          // 10 min of polls: at most one attempt per floor, where the
          // round-1 gate made one every other poll.
          CHECK(at.size() <= (size_t)(t - 1000) / kFloor + 1);
        }
}

// Review M1. A user action (feeder URL, range, location, a Wi-Fi join; all
// call feederKick()) is a changed situation: the exponent goes. The floor
// does not -- a user tapping the range stepper is not a reason to hammer.
TEST(cloud_gate_a_kick_resets_the_exponent_but_not_the_floor) {
  CloudGate g = cloudGateMake();
  failToTheCap(g, 10000);
  CHECK(cloudPassBegin(g, true, 0, 11000));                // the same sequence: no reset
  CHECK_EQ(cloudGateWaitMs(g, 11000), kCap - 1000);
  CHECK(cloudPassBegin(g, true, 1, 12000));                // kicked
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK_EQ(cloudGateWaitMs(g, 12000), kFloor - 2000);
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 12000), (int)CPASS_FAIL);
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 10000 + kFloor), (int)CPASS_TRY_CLOUD);
  cloudGateResult(g, CLOUD_FAILED, CF_HTTP_STATUS, 10000 + kFloor + 500);
  CHECK_EQ(cloudGateWaitMs(g, 10000 + kFloor + 500), kBase);
  // Seen once: the same sequence again does not reset a second time.
  const uint32_t t2 = 10000 + kFloor + 500 + kBase;
  CHECK(pass(g, t2, FEED_UNREACHABLE, 500, 1));
  CHECK_EQ(cloudGateWaitMs(g, t2 + 500), 2 * kBase);
  CHECK(cloudPassBegin(g, true, 1, t2 + 2500));
  CHECK_EQ(cloudGateWaitMs(g, t2 + 2500), 2 * kBase - 2000);
  // A kick on every poll still cannot beat the floor.
  CloudGate h = cloudGateMake();
  std::vector<uint32_t> at;
  uint32_t seq = 0;
  for (uint32_t t = 0; t < 120000; t += AR_POLL_LOCAL_MS)
    if (pass(h, t, FEED_UNREACHABLE, 400, ++seq)) at.push_back(t);
  CHECK(at.size() >= 10);
  for (size_t i = 1; i < at.size(); i++) CHECK(at[i] - (at[i - 1] + 400) >= kFloor);
}

// Security L2. While Wi-Fi is down the pass stops at once, and the situation
// has changed: the exponent goes, the floor stays.
TEST(cloud_gate_wifi_down_stops_the_pass_and_resets_the_exponent) {
  CloudGate g = cloudGateMake();
  failToTheCap(g, 10000);
  CHECK(!cloudPassBegin(g, false, 0, 11000));
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK_EQ(cloudGateWaitMs(g, 11000), kFloor - 1000);
  CHECK(cloudPassBegin(g, true, 0, 12000));               // back
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 12000), (int)CPASS_FAIL);
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 10000 + kFloor), (int)CPASS_TRY_CLOUD);
  // A kick seen while Wi-Fi is down is still consumed.
  CloudGate h = cloudGateMake();
  CHECK(!cloudPassBegin(h, false, 7, 0));
  cloudGateResult(h, CLOUD_FAILED, CF_TRANSPORT, 100);
  cloudGateResult(h, CLOUD_FAILED, CF_TRANSPORT, 100);
  CHECK(cloudPassBegin(h, true, 7, 200));
  CHECK_EQ((int)cloudGateFails(h), 2);
}

// A local feeder answering 404 or 500 sends us to the cloud, so it must not
// reset the backoff: that would re-open the 2 s loop this gate exists to close.
TEST(cloud_gate_local_http_error_does_not_reset) {
  CloudGate g = cloudGateMake();
  cloudGateResult(g, CLOUD_FAILED, CF_HTTP_STATUS, 0);
  cloudGateResult(g, CLOUD_FAILED, CF_HTTP_STATUS, 0);   // next wait 32 s, now 16 s
  for (uint32_t t = 2000; t < 16000; t += 2000) {
    CHECK_EQ((int)cloudPassPlan(g, FEED_HTTP_ERROR, t), (int)CPASS_FAIL);
    CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, t), (int)CPASS_FAIL);
  }
  CHECK_EQ((int)cloudGateFails(g), 2);
  CHECK_EQ((int)cloudPassPlan(g, FEED_HTTP_ERROR, 16000), (int)CPASS_TRY_CLOUD);
}

// R2-C5 and security L1: a pass that found the TLS slot held, or could not
// form the query, made no attempt. It must leave the gate as it was -- no
// backoff, no floor, no count -- so the next poll runs.
TEST(cloud_gate_not_tried_changes_nothing) {
  CloudGate g = cloudGateMake();
  CHECK(pass(g, 100, FEED_UNREACHABLE, 100, 0, CLOUD_NOT_TRIED));
  CHECK(pass(g, 2100, FEED_UNREACHABLE, 100, 0, CLOUD_NOT_TRIED));
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK_EQ(g.failuresTotal, 0u);
  CHECK_EQ(cloudGateWaitMs(g, 2200), 0u);
  cloudGateResult(g, CLOUD_FAILED, CF_PARSE, 3000);
  const uint32_t w = cloudGateWaitMs(g, 3000);
  cloudGateResult(g, CLOUD_NOT_TRIED, CF_TRANSPORT, 4000);
  CHECK_EQ(cloudGateWaitMs(g, 3000), w);
  CHECK_EQ((int)cloudGateFails(g), 1);
  CHECK_EQ(g.failuresTotal, 1u);
  CHECK_EQ((int)g.lastFail, (int)CF_PARSE);
}

// Review M4 (rule 18): cloudGateResult is the one place a cloud failure is
// counted. Every FAILED counts once with its reason; nothing else counts.
TEST(cloud_gate_counts_every_failure_once_with_its_reason) {
  CloudGate g = cloudGateMake();
  const CloudFail why[] = {CF_TRANSPORT, CF_HTTP_STATUS, CF_FRAMING_REFUSED,
                           CF_BODY_FRAMING, CF_BODY_BUDGET, CF_PARSE};
  uint32_t n = 0;
  for (CloudFail f : why) {
    cloudGateResult(g, CLOUD_FAILED, f, 1000 * (n + 1));
    CHECK_EQ(g.failuresTotal, ++n);
    CHECK_EQ((int)g.lastFail, (int)f);
    cloudGateResult(g, CLOUD_NOT_TRIED, CF_NONE, 0);
    CHECK_EQ(g.failuresTotal, n);
  }
  cloudGateResult(g, CLOUD_OK, CF_NONE, 99000);
  CHECK_EQ(g.failuresTotal, n);                  // a counter, not a streak
  CHECK_EQ((int)g.lastFail, (int)CF_PARSE);      // the LAST failure's reason
  CHECK_EQ((int)cloudGateFails(g), 0);           // the streak is what resets
}

TEST(cloud_gate_classifies_a_failed_attempt) {
  CHECK_EQ((int)cloudFailClass(-1, false, false, false, FPE_OK), (int)CF_TRANSPORT);
  CHECK_EQ((int)cloudFailClass(-11, false, false, false, FPE_OK), (int)CF_TRANSPORT);
  CHECK_EQ((int)cloudFailClass(0, false, false, false, FPE_OK), (int)CF_TRANSPORT);
  CHECK_EQ((int)cloudFailClass(426, false, false, false, FPE_OK), (int)CF_HTTP_STATUS);
  CHECK_EQ((int)cloudFailClass(404, true, true, true, FPE_TRUNCATED), (int)CF_HTTP_STATUS);
  CHECK_EQ((int)cloudFailClass(204, false, false, false, FPE_OK), (int)CF_HTTP_STATUS);
  CHECK_EQ((int)cloudFailClass(200, true, false, false, FPE_OK), (int)CF_FRAMING_REFUSED);
  CHECK_EQ((int)cloudFailClass(200, true, true, true, FPE_TRUNCATED), (int)CF_FRAMING_REFUSED);
  CHECK_EQ((int)cloudFailClass(200, false, true, false, FPE_TRUNCATED), (int)CF_BODY_FRAMING);
  CHECK_EQ((int)cloudFailClass(200, false, true, true, FPE_TRUNCATED), (int)CF_BODY_FRAMING);
  CHECK_EQ((int)cloudFailClass(200, false, false, true, FPE_TRUNCATED), (int)CF_BODY_BUDGET);
  CHECK_EQ((int)cloudFailClass(200, false, false, false, FPE_NO_ARRAY), (int)CF_PARSE);
  CHECK_EQ((int)cloudFailClass(200, false, false, false, FPE_NO_MEMORY), (int)CF_PARSE);
  CHECK_EQ((int)cloudFailClass(200, false, false, false, FPE_OK), (int)CF_NONE);
  // A feed that parsed has been applied (fetchParse posted it): whatever
  // the body client or the budget said afterwards, it is not a failure.
  CHECK_EQ((int)cloudFailClass(200, false, true, false, FPE_OK), (int)CF_NONE);
  CHECK_EQ((int)cloudFailClass(200, false, false, true, FPE_OK), (int)CF_NONE);
  CHECK_EQ((int)cloudFailClass(200, false, true, true, FPE_OK), (int)CF_NONE);
}

TEST(cloud_gate_across_the_millis_wrap) {
  CloudGate g = cloudGateMake();
  const uint32_t nearWrap = 0xFFFFFFFFu - 3000u;
  cloudGateResult(g, CLOUD_FAILED, CF_TRANSPORT, nearWrap);   // until = 4999 after the wrap
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, nearWrap + 2000), (int)CPASS_FAIL);
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, 4000), (int)CPASS_FAIL);
  CHECK_EQ(cloudGateWaitMs(g, 4000), 999u);
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, nearWrap + kBase), (int)CPASS_TRY_CLOUD);
  CHECK_EQ(cloudGateWaitMs(g, nearWrap + kBase), 0u);
  // The floor across the wrap, after a reset.
  CloudGate f = cloudGateMake();
  failToTheCap(f, nearWrap);
  CHECK(cloudPassBegin(f, true, 1, nearWrap + 1000));
  CHECK_EQ((int)cloudPassPlan(f, FEED_UNREACHABLE, nearWrap + kFloor - 1), (int)CPASS_FAIL);
  CHECK_EQ(cloudGateWaitMs(f, nearWrap + kFloor - 1), 1u);
  CHECK_EQ((int)cloudPassPlan(f, FEED_UNREACHABLE, nearWrap + kFloor), (int)CPASS_TRY_CLOUD);
  // Ten minutes straddling the wrap behave like any other ten.
  CloudGate h = cloudGateMake();
  const std::vector<uint32_t> at = simulate(h, 0xFFFFFFFFu - 300000u, 600000, 30, 1200);
  CHECK_EQ(at.size(), (size_t)7);
  for (size_t i = 1; i < at.size(); i++) CHECK((uint32_t)(at[i] - at[i - 1]) >= step(i));
}

// A failure followed by 49.7 days of a working local feeder: the elapsed
// time since that failure reads small again, and must not shut the floor on
// the first miss. Any pass that sees the floor run out forgets it.
TEST(cloud_gate_an_old_floor_does_not_come_back_after_the_wrap) {
  CloudGate g = cloudGateMake();
  cloudGateResult(g, CLOUD_FAILED, CF_TRANSPORT, 1000);
  CHECK(cloudPassBegin(g, true, 0, 1000 + kFloor));
  CHECK_EQ((int)cloudPassPlan(g, FEED_OK, 1000 + kFloor), (int)CPASS_LOCAL_OK);
  const uint32_t later = 1000u + 500u;                     // 2^32 ms + 500 ms on
  CHECK(cloudPassBegin(g, true, 0, later));
  CHECK_EQ(cloudGateWaitMs(g, later), 0u);
  CHECK_EQ((int)cloudPassPlan(g, FEED_UNREACHABLE, later), (int)CPASS_TRY_CLOUD);
  // The same, seen only by cloudPassBegin (Wi-Fi down the whole time).
  CloudGate h = cloudGateMake();
  cloudGateResult(h, CLOUD_FAILED, CF_TRANSPORT, 1000);
  CHECK(!cloudPassBegin(h, false, 0, 1000 + kFloor));
  CHECK(cloudPassBegin(h, true, 0, later));
  CHECK_EQ((int)cloudPassPlan(h, FEED_UNREACHABLE, later), (int)CPASS_TRY_CLOUD);
}

// Security L7. A query that cannot be formed is found before the TLS slot is
// taken; it is logged once, then again only after a user action or after a
// query that could be formed -- not every 2 s poll. It moves nothing else.
TEST(cloud_gate_an_unformable_query_is_logged_once_per_change) {
  CloudGate g = cloudGateMake();
  CHECK(cloudGateNoteUrl(g, false, 0));               // the first refusal
  for (int i = 0; i < 100; i++) CHECK(!cloudGateNoteUrl(g, false, 0));
  CHECK(cloudGateNoteUrl(g, false, 1));               // the user changed something
  CHECK(!cloudGateNoteUrl(g, false, 1));
  CHECK(!cloudGateNoteUrl(g, true, 1));               // a formed query is never logged...
  CHECK(cloudGateNoteUrl(g, false, 1));               // ...and re-arms the log
  CHECK(!cloudGateNoteUrl(g, false, 1));
  CHECK_EQ(g.failuresTotal, 0u);
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK_EQ(cloudGateWaitMs(g, 0), 0u);
  CHECK(!g.floorArmed);
}
