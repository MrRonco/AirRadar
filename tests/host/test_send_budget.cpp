// Host tests for logic/send_budget (review R2-S2): a client that reads its
// response slowly, or not at all, holds loop() for one budget and no longer.
#include "minitest.h"
#include "logic/send_budget.h"
#include <vector>

namespace {
// A socket with a reader on the far end. Each send() accepts at most
// `perCall` bytes and costs `sendCostMs`; wait() lets the clock run.
struct FakeSock {
  uint32_t clock = 0;
  size_t   perCall = SIZE_MAX;
  uint32_t sendCostMs = 0;
  int      failAfterCalls = -1;   // <0: never fail
  int      calls = 0;
  uint32_t longestWait = 0;
  std::vector<uint8_t> got;
};

int fsSend(void* c, const uint8_t* p, size_t n) {
  FakeSock* s = static_cast<FakeSock*>(c);
  s->clock += s->sendCostMs;
  if (s->failAfterCalls >= 0 && s->calls >= s->failAfterCalls) return -1;
  s->calls++;
  const size_t k = n < s->perCall ? n : s->perCall;
  s->got.insert(s->got.end(), p, p + k);
  return (int)k;
}
void fsWait(void* c, uint32_t ms) {
  FakeSock* s = static_cast<FakeSock*>(c);
  if (ms > s->longestWait) s->longestWait = ms;
  s->clock += ms;
}
uint32_t fsNow(void* c) { return static_cast<FakeSock*>(c)->clock; }

SendOps opsFor(FakeSock& s) { return SendOps{&s, fsSend, fsWait, fsNow}; }

const uint32_t kTotal = 1500, kSlice = 20;
std::vector<uint8_t> payload(size_t n) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; i++) v[i] = (uint8_t)(i * 7);
  return v;
}
}  // namespace

TEST(a_reader_that_keeps_up_gets_the_whole_response) {
  FakeSock s;
  s.perCall = 1436;
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  const auto body = payload(40000);
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), body.data(), body.size()), body.size());
  CHECK(!b.spent);
  CHECK(s.got == body);
  CHECK_EQ(b.sent, body.size());
}

// The reviewer's first case: a client that reads nothing at all held loop()
// for ~10 s (10 retries x 1 s select).
TEST(a_reader_that_reads_nothing_is_dropped_at_the_deadline) {
  FakeSock s;
  s.perCall = 0;
  s.clock = 5000;
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  const auto body = payload(8000);
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), body.data(), body.size()), 0u);
  CHECK(b.spent);
  CHECK(!b.failed);
  CHECK(s.clock - 5000 >= kTotal);
  CHECK(s.clock - 5000 <= kTotal + kSlice);
  CHECK(s.longestWait <= kSlice);
}

// The reviewer's second case: one byte per call kept resetting the core's
// retry count, so the write never ended. The budget ends it.
TEST(a_one_byte_trickle_gives_up_within_the_budget) {
  FakeSock s;
  s.perCall = 1;
  s.sendCostMs = 3;
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  const auto body = payload(1152054);            // the size of /screen.bmp
  const size_t n = sendBudgetWrite(b, opsFor(s), body.data(), body.size());
  CHECK(n < body.size());
  CHECK(n > 0);
  CHECK(b.spent);
  CHECK(s.clock <= kTotal + kSlice + s.sendCostMs);
  CHECK_EQ(b.sent, n);
}

// One budget per response: the header write and the body write share it, and
// once spent, nothing more is attempted on the socket.
TEST(the_budget_covers_the_whole_response_not_each_write) {
  FakeSock s;
  s.perCall = 1;
  s.sendCostMs = 100;                            // 10 bytes a second
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  const auto head = payload(10);
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), head.data(), head.size()), head.size());
  CHECK(!b.spent);
  const auto body = payload(100);
  const size_t n = sendBudgetWrite(b, opsFor(s), body.data(), body.size());
  CHECK(n < body.size());
  CHECK(b.spent);
  CHECK_EQ(b.sent, head.size() + n);
  const int callsAtExpiry = s.calls;
  const uint32_t clockAtExpiry = s.clock;
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), body.data(), body.size()), 0u);
  CHECK_EQ(s.calls, callsAtExpiry);
  CHECK_EQ(s.clock, clockAtExpiry);
}

TEST(a_failed_socket_stops_at_once) {
  FakeSock s;
  s.perCall = 100;
  s.failAfterCalls = 2;
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  const auto body = payload(1000);
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), body.data(), body.size()), 200u);
  CHECK(b.failed);
  CHECK(b.spent);
  CHECK_EQ(s.clock, 0u);                          // no waiting on a dead socket
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), body.data(), body.size()), 0u);
}

TEST(the_deadline_is_wrap_safe) {
  FakeSock s;
  s.perCall = 0;
  s.clock = UINT32_MAX - 100;
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  const auto body = payload(10);
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), body.data(), body.size()), 0u);
  CHECK(b.spent);
  CHECK(s.clock < 2000u);                         // wrapped, then stopped
  CHECK(s.clock >= kTotal - 101);
}

TEST(an_empty_write_costs_nothing) {
  FakeSock s;
  SendBudget b;
  sendBudgetStart(b, s.clock, kTotal, kSlice);
  CHECK_EQ(sendBudgetWrite(b, opsFor(s), nullptr, 0), 0u);
  CHECK(!b.spent);
  CHECK_EQ(s.calls, 0);
}

// A send that claims more than it was offered must not run the cursor past
// the buffer.
TEST(an_overclaiming_send_is_clamped) {
  struct Liar {
    static int send(void*, const uint8_t*, size_t n) { return (int)n + 50; }
    static void wait(void*, uint32_t) {}
    static uint32_t now(void*) { return 0; }
  };
  SendOps ops{nullptr, Liar::send, Liar::wait, Liar::now};
  SendBudget b;
  sendBudgetStart(b, 0, kTotal, kSlice);
  const auto body = payload(10);
  CHECK_EQ(sendBudgetWrite(b, ops, body.data(), body.size()), 10u);
  CHECK_EQ(b.sent, 10u);
}
