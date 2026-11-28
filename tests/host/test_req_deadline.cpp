// Host tests for logic/req_deadline: the cloud request's header-phase
// deadline and byte cap (security review of rule 41, M2).
#include "minitest.h"
#include "logic/req_deadline.h"

TEST(req_deadline_unarmed_never_passes_and_caps_nothing) {
  ReqDeadline d;
  reqDeadlineInit(d);
  CHECK(!reqDeadlineCheck(d, 0));
  CHECK(!reqDeadlineCheck(d, 0xFFFFFFFFu));
  CHECK_EQ(reqDeadlineAllow(d, 100000), (size_t)100000);
  reqDeadlineCount(d, 100000);                 // ignored
  CHECK(!reqDeadlineCheck(d, 5));
  CHECK_EQ(reqDeadlineAllow(d, 7), (size_t)7);
}

TEST(req_deadline_passes_at_its_limit) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlineArm(d, 1000, 20000, 8192);
  CHECK(!reqDeadlineCheck(d, 1000));
  CHECK(!reqDeadlineCheck(d, 20999));
  CHECK(reqDeadlineCheck(d, 21000));
  CHECK(d.passed);
}

TEST(req_deadline_zero_passes_at_once) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlineArm(d, 500, 0, 8192);
  CHECK(reqDeadlineCheck(d, 500));
  ReqDeadline b;
  reqDeadlineInit(b);
  reqDeadlineArm(b, 500, 20000, 0);
  CHECK(reqDeadlineCheck(b, 500));
  CHECK_EQ(reqDeadlineAllow(b, 10), (size_t)0);
}

// Once passed it stays passed: a clock read that looks earlier (or a
// wrapped one, 49.7 days on) cannot reopen the request.
TEST(req_deadline_latches) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlineArm(d, 1000, 2000, 8192);
  CHECK(reqDeadlineCheck(d, 3000));
  CHECK(reqDeadlineCheck(d, 1500));
  CHECK(reqDeadlineCheck(d, 1000u + 0x80000000u));
  CHECK(reqDeadlineCheck(d, 0));
}

TEST(req_deadline_across_the_millis_wrap) {
  ReqDeadline d;
  reqDeadlineInit(d);
  const uint32_t t0 = 0xFFFFFFFFu - 1000u;
  reqDeadlineArm(d, t0, 5000, 8192);
  CHECK(!reqDeadlineCheck(d, t0 + 999));       // still before the wrap
  CHECK(!reqDeadlineCheck(d, 3000));           // 4,001 ms on, after the wrap
  CHECK(!reqDeadlineCheck(d, 3998));
  CHECK(reqDeadlineCheck(d, 3999));            // 5,000 ms on
}

// The byte cap: readStringUntil() grows one String until '\n', so bytes are
// bounded as well as time. Never more than the cap is allowed through, and
// reaching it passes the deadline.
TEST(req_deadline_caps_the_bytes) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlineArm(d, 0, 20000, 100);
  CHECK_EQ(reqDeadlineAllow(d, 60), (size_t)60);
  reqDeadlineCount(d, 60);
  CHECK(!reqDeadlineCheck(d, 1));
  CHECK_EQ(reqDeadlineAllow(d, 60), (size_t)40);
  CHECK_EQ(reqDeadlineAllow(d, 39), (size_t)39);
  reqDeadlineCount(d, 39);
  CHECK(!reqDeadlineCheck(d, 2));
  CHECK_EQ(reqDeadlineAllow(d, 1000), (size_t)1);
  reqDeadlineCount(d, 1);
  CHECK(reqDeadlineCheck(d, 3));               // 100 of 100: passed
  CHECK_EQ(reqDeadlineAllow(d, 1000), (size_t)0);
  // A count past the cap (a read the caller did not clamp) saturates.
  ReqDeadline o;
  reqDeadlineInit(o);
  reqDeadlineArm(o, 0, 20000, 100);
  reqDeadlineCount(o, 0xFFFFFFFFu);
  reqDeadlineCount(o, 0xFFFFFFFFu);
  CHECK(reqDeadlineCheck(o, 1));
  CHECK_EQ(reqDeadlineAllow(o, 5), (size_t)0);
}

// Disarmed when the headers are in: the body has its own budget, and a
// passed header deadline does not leak into it. Re-arming starts afresh.
TEST(req_deadline_disarm_and_rearm) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlineArm(d, 0, 1000, 100);
  reqDeadlineCount(d, 50);
  reqDeadlineDisarm(d);
  CHECK(!reqDeadlineCheck(d, 999999));
  CHECK_EQ(reqDeadlineAllow(d, 500), (size_t)500);
  CHECK(!d.passed);
  reqDeadlineArm(d, 2000, 1000, 100);
  CHECK(reqDeadlineCheck(d, 2000) == false);
  CHECK_EQ(reqDeadlineAllow(d, 500), (size_t)100);   // the byte count restarted too
  CHECK(reqDeadlineCheck(d, 3000));
  reqDeadlineDisarm(d);
  CHECK(!reqDeadlineCheck(d, 3001));
}

// Code re-check 1: pended at the GET, armed when the connection is up, so
// connect and TLS (bounded on their own) do not eat the response's budget.
TEST(req_deadline_pended_arms_at_the_connection) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlinePend(d, 20000, 100);
  CHECK(!reqDeadlineCheck(d, 0));
  CHECK(!reqDeadlineCheck(d, 0x7FFFFFFFu));          // pending: nothing passes
  CHECK_EQ(reqDeadlineAllow(d, 500), (size_t)500);   // and nothing is capped
  reqDeadlineCount(d, 500);
  reqDeadlineConnected(d, 15000);
  CHECK(!reqDeadlineCheck(d, 34999));
  CHECK_EQ(reqDeadlineAllow(d, 500), (size_t)100);   // the cap starts at the connection
  CHECK(reqDeadlineCheck(d, 35000));
  // Once only: a second connection does not restart it.
  ReqDeadline e;
  reqDeadlineInit(e);
  reqDeadlinePend(e, 1000, 100);
  reqDeadlineConnected(e, 0);
  reqDeadlineConnected(e, 900);
  CHECK(reqDeadlineCheck(e, 1000));
}

TEST(req_deadline_connected_without_a_pend_and_a_disarmed_pend) {
  ReqDeadline d;
  reqDeadlineInit(d);
  reqDeadlineConnected(d, 0);
  CHECK(!reqDeadlineCheck(d, 0xFFFFFFFFu));
  reqDeadlinePend(d, 0, 100);
  reqDeadlineDisarm(d);
  reqDeadlineConnected(d, 5);
  CHECK(!reqDeadlineCheck(d, 5));
  reqDeadlinePend(d, 0, 100);                        // a zero budget passes at the connection
  reqDeadlineConnected(d, 7);
  CHECK(reqDeadlineCheck(d, 7));
  // An explicit arm replaces a pend.
  ReqDeadline a;
  reqDeadlineInit(a);
  reqDeadlinePend(a, 1, 100);
  reqDeadlineArm(a, 100, 1000, 100);
  reqDeadlineConnected(a, 5000);
  CHECK(reqDeadlineCheck(a, 1100));
  CHECK(!a.pending);
}
