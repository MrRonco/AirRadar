// Host tests for logic/cloud_gate: the cloud fallback's backoff (HIL 15/22).
#include <vector>
#include "minitest.h"
#include "config.h"
#include "logic/cloud_gate.h"

namespace {
const uint32_t kBase = AR_POLL_CLOUD_MS;
const uint32_t kCap = AR_CLOUD_BACKOFF_CAP_MS;

// The feeder with its local feeder gone: a poll every AR_POLL_LOCAL_MS, the
// local pass failing in localMs, and every cloud attempt failing after
// cloudMs. Returns the start time of every cloud attempt in [t0, t0 + span).
std::vector<uint32_t> simulate(CloudGate& g, uint32_t t0, uint32_t span, uint32_t localMs,
                               uint32_t cloudMs) {
  std::vector<uint32_t> at;
  for (uint32_t t = 0; t < span; t += AR_POLL_LOCAL_MS) {
    const uint32_t now = t0 + t + localMs;
    if (!cloudGateAfterLocal(g, FEED_UNREACHABLE, now)) continue;
    at.push_back(now);
    cloudGateResult(g, CLOUD_FAILED, now + cloudMs);
  }
  return at;
}

// The wait the i-th failure (from 1) imposes: kBase doubled i-1 times, capped.
uint32_t step(size_t i) {
  uint64_t w = kBase;
  for (size_t k = 1; k < i && w < kCap; k++) w *= 2;
  return w > kCap ? kCap : (uint32_t)w;
}
}  // namespace

TEST(cloud_gate_constants) {
  CHECK_EQ(kBase, 8000u);
  CHECK_EQ(kCap, 300000u);
  CHECK(kCap >= kBase);
  CHECK(AR_POLL_LOCAL_MS < kBase);
}

TEST(cloud_gate_fresh_gate_follows_the_local_outcome) {
  CloudGate g;
  cloudGateInit(g);
  // Only a local feeder that is not there (or refused) sends us to the cloud.
  CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, 0));
  CHECK(cloudGateAfterLocal(g, FEED_HTTP_ERROR, 0));
  CHECK(!cloudGateAfterLocal(g, FEED_OK, 0));
  CHECK(!cloudGateAfterLocal(g, FEED_BAD_BODY, 0));
  CHECK(!cloudGateAfterLocal(g, FEED_NOT_A_FEED, 0));
  CHECK_EQ(cloudGateWaitMs(g, 0), 0u);
  CHECK_EQ((int)cloudGateFails(g), 0);
}

// The wait after each failure: 8, 16, 32, 64, 128, 256 s, then 300 s for good.
TEST(cloud_gate_doubles_from_the_cloud_cadence_to_the_cap) {
  CloudGate g;
  cloudGateInit(g);
  const uint32_t want[] = {8000, 16000, 32000, 64000, 128000, 256000, 300000, 300000, 300000};
  uint32_t t = 1000;
  for (uint32_t w : want) {
    CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, t));
    cloudGateResult(g, CLOUD_FAILED, t);
    CHECK_EQ(cloudGateWaitMs(g, t), w);
    CHECK(!cloudGateAfterLocal(g, FEED_UNREACHABLE, t + w - 1));
    CHECK_EQ(cloudGateWaitMs(g, t + w - 1), 1u);
    t += w;
    CHECK_EQ(cloudGateWaitMs(g, t), 0u);
  }
  CHECK_EQ((int)cloudGateFails(g), 9);
}

// What HIL 15 observes: the first 10 min of a failing cloud with the local
// feeder gone, polled at 2 s. v7.3.0 made 300 attempts here.
TEST(cloud_gate_first_ten_minutes_and_an_hour_at_the_cap) {
  CloudGate g;
  cloudGateInit(g);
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

TEST(cloud_gate_success_resets) {
  CloudGate g;
  cloudGateInit(g);
  uint32_t t = 0;
  for (int i = 0; i < 5; i++) {
    cloudGateResult(g, CLOUD_FAILED, t);
    t += cloudGateWaitMs(g, t);
  }
  CHECK_EQ((int)cloudGateFails(g), 5);
  CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, t));
  cloudGateResult(g, CLOUD_OK, t + 900);
  CHECK_EQ((int)cloudGateFails(g), 0);
  CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, t + 2000));   // no wait after a success
  cloudGateResult(g, CLOUD_FAILED, t + 3000);
  CHECK_EQ(cloudGateWaitMs(g, t + 3000), kBase);               // and the schedule restarts
}

// The local feeder came back (answered with a body): the history goes, so
// when it next disappears the cloud is tried on the first poll.
TEST(cloud_gate_local_recovery_resets) {
  const FeedOutcome answered[] = {FEED_OK, FEED_BAD_BODY, FEED_NOT_A_FEED};
  for (FeedOutcome o : answered) {
    CloudGate g;
    cloudGateInit(g);
    for (int i = 0; i < 7; i++) cloudGateResult(g, CLOUD_FAILED, 10000);   // 8 s ... 256 s, then the cap
    CHECK_EQ(cloudGateWaitMs(g, 10000), kCap);
    CHECK(!cloudGateAfterLocal(g, o, 12000));
    CHECK_EQ((int)cloudGateFails(g), 0);
    CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, 14000));
    cloudGateResult(g, CLOUD_FAILED, 15000);
    CHECK_EQ(cloudGateWaitMs(g, 15000), kBase);
  }
}

// A local feeder answering 404 or 500 sends us to the cloud, so it must not
// reset the backoff: that would re-open the 2 s loop this gate exists to close.
TEST(cloud_gate_local_http_error_does_not_reset) {
  CloudGate g;
  cloudGateInit(g);
  cloudGateResult(g, CLOUD_FAILED, 0);
  cloudGateResult(g, CLOUD_FAILED, 0);              // next wait 32 s, now 16 s
  for (uint32_t t = 2000; t < 16000; t += 2000) {
    CHECK(!cloudGateAfterLocal(g, FEED_HTTP_ERROR, t));
    CHECK(!cloudGateAfterLocal(g, FEED_UNREACHABLE, t));
  }
  CHECK_EQ((int)cloudGateFails(g), 2);
  CHECK(cloudGateAfterLocal(g, FEED_HTTP_ERROR, 16000));
}

// R2-C5: a cloud pass that found the TLS slot held made no attempt. It must
// leave the gate as it was, so the next poll -- the one that preempts -- runs.
TEST(cloud_gate_not_tried_changes_nothing) {
  CloudGate g;
  cloudGateInit(g);
  CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, 100));
  cloudGateResult(g, CLOUD_NOT_TRIED, 200);
  CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, 2100));
  CHECK_EQ((int)cloudGateFails(g), 0);
  cloudGateResult(g, CLOUD_FAILED, 3000);
  const uint32_t w = cloudGateWaitMs(g, 3000);
  cloudGateResult(g, CLOUD_NOT_TRIED, 4000);
  CHECK_EQ(cloudGateWaitMs(g, 3000), w);
  CHECK_EQ((int)cloudGateFails(g), 1);
}

TEST(cloud_gate_across_the_millis_wrap) {
  CloudGate g;
  cloudGateInit(g);
  const uint32_t nearWrap = 0xFFFFFFFFu - 3000u;
  cloudGateResult(g, CLOUD_FAILED, nearWrap);         // until = 4999 after the wrap
  CHECK(!cloudGateAfterLocal(g, FEED_UNREACHABLE, nearWrap + 2000));
  CHECK(!cloudGateAfterLocal(g, FEED_UNREACHABLE, 4000));
  CHECK_EQ(cloudGateWaitMs(g, 4000), 999u);
  CHECK(cloudGateAfterLocal(g, FEED_UNREACHABLE, nearWrap + kBase));
  CHECK_EQ(cloudGateWaitMs(g, nearWrap + kBase), 0u);
  // Ten minutes straddling the wrap behave like any other ten.
  CloudGate h;
  cloudGateInit(h);
  const std::vector<uint32_t> at = simulate(h, 0xFFFFFFFFu - 300000u, 600000, 30, 1200);
  CHECK_EQ(at.size(), (size_t)7);
  for (size_t i = 1; i < at.size(); i++) CHECK((uint32_t)(at[i] - at[i - 1]) >= step(i));
}
