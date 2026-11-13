// Host tests for logic/core_lock: a raw lwIP call made from an application
// task must hold the TCPIP core lock (CLAUDE.md rule 42).
//
// The fake below is the prebuilt liblwip.a of esp32 core 3.3.10, as far as
// the wrapper depends on it, read from its disassembly:
//  - sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER) answers TRUE while the
//    lwIP thread does not exist yet, and otherwise "this task holds the lock";
//  - sys_thread_tcpip(LWIP_CORE_IS_TCPIP_INITIALIZED) answers "it exists";
//  - the lock is xQueueCreateMutex(queueQUEUE_TYPE_MUTEX): NOT recursive, so a
//    task that takes it twice blocks for ever;
//  - LWIP_ASSERT_CORE_LOCKED() (CONFIG_LWIP_CHECK_THREAD_SAFETY=y) asserts the
//    holder query inside udp_remove(), which dns_clear_cache() reaches through
//    dns_call_found() when a lookup is still in flight. That assert is the
//    RC5 reboot.
#include "minitest.h"
#include "logic/core_lock.h"
#include <string>

namespace {

struct FakeLwip {
  bool stackUp = true;
  int  holder = 0;       // task id holding the lock, 0 = nobody
  int  me = 1;           // the calling task
  int  locks = 0, unlocks = 0, deadlocks = 0, asserts = 0, clears = 0;
  std::string log;
};
FakeLwip g;

bool fakeStackUp() { return g.stackUp; }
bool fakeQueryHolder() { return !g.stackUp || g.holder == g.me; }
void fakeLock() {
  g.log += "L";
  if (g.holder == g.me) { ++g.deadlocks; return; }   // non-recursive mutex
  g.holder = g.me;
  ++g.locks;
}
void fakeUnlock() {
  g.log += "U";
  if (g.holder == g.me) g.holder = 0;
  ++g.unlocks;
}
// dns_clear_cache() with a lookup in flight: udp_remove() asserts the lock.
void fakeDnsClearCache() {
  g.log += "C";
  ++g.clears;
  if (!fakeQueryHolder()) ++g.asserts;
}

const CoreLockOps kOps = {fakeStackUp, fakeQueryHolder, fakeLock, fakeUnlock};

void reset(bool stackUp, int holder) {
  g = FakeLwip();
  g.stackUp = stackUp;
  g.holder = holder;
}

}  // namespace

// A check on the MODEL, not on the firmware: the fake must be able to fail,
// or the tests below that pass against it prove nothing (rule 27). A bare
// call from a task that does not hold the lock trips its assert, as the
// RC5 call did on the device. What runs on the device is checked by
// tests/release/dns-clear-locked.sh.
TEST(core_lock_model_asserts_on_a_bare_call) {
  reset(true, 0);
  fakeDnsClearCache();
  CHECK_EQ(g.asserts, 1);
  reset(true, 7);          // another task (the lwIP thread) holds it
  fakeDnsClearCache();
  CHECK_EQ(g.asserts, 1);
}

TEST(core_lock_plan_table) {
  CHECK_EQ((int)coreLockPlan(true, false), (int)CORE_LOCK_TAKE);
  CHECK_EQ((int)coreLockPlan(true, true), (int)CORE_LOCK_HELD);
  // No lwIP thread: the lock does not exist yet, and there is nobody to race.
  CHECK_EQ((int)coreLockPlan(false, false), (int)CORE_LOCK_NO_STACK);
  CHECK_EQ((int)coreLockPlan(false, true), (int)CORE_LOCK_NO_STACK);
}

TEST(core_lock_takes_the_lock_around_the_call) {
  reset(true, 0);
  CHECK_EQ((int)coreLockRun(kOps, fakeDnsClearCache), (int)CORE_LOCK_TAKE);
  CHECK_EQ(g.log, std::string("LCU"));
  CHECK_EQ(g.asserts, 0);
  CHECK_EQ(g.clears, 1);
  CHECK_EQ(g.holder, 0);   // released
}

TEST(core_lock_waits_its_turn_when_another_task_holds_it) {
  // The lwIP thread (task 7) is mid-packet. The holder query says "not
  // you", so the lock is taken: on the device lock() blocks until task 7
  // lets go, and the fake hands it over at once.
  reset(true, 7);
  CHECK_EQ((int)coreLockRun(kOps, fakeDnsClearCache), (int)CORE_LOCK_TAKE);
  CHECK_EQ(g.asserts, 0);
  CHECK_EQ(g.locks, 1);
  CHECK_EQ(g.unlocks, 1);
}

TEST(core_lock_does_not_relock_when_the_caller_holds_it) {
  // Taking a non-recursive mutex twice hangs the task for ever.
  reset(true, 1);
  CHECK_EQ((int)coreLockRun(kOps, fakeDnsClearCache), (int)CORE_LOCK_HELD);
  CHECK_EQ(g.log, std::string("C"));
  CHECK_EQ(g.deadlocks, 0);
  CHECK_EQ(g.asserts, 0);
  CHECK_EQ(g.holder, 1);   // still the caller's: not ours to release
}

TEST(core_lock_runs_bare_before_the_stack_exists) {
  reset(false, 0);
  CHECK_EQ((int)coreLockRun(kOps, fakeDnsClearCache), (int)CORE_LOCK_NO_STACK);
  CHECK_EQ(g.log, std::string("C"));
  CHECK_EQ(g.locks, 0);
  CHECK_EQ(g.asserts, 0);
}

TEST(core_lock_balanced_over_many_calls) {
  reset(true, 0);
  for (int i = 0; i < 1000; ++i) coreLockRun(kOps, fakeDnsClearCache);
  CHECK_EQ(g.locks, 1000);
  CHECK_EQ(g.unlocks, 1000);
  CHECK_EQ(g.clears, 1000);
  CHECK_EQ(g.asserts, 0);
  CHECK_EQ(g.deadlocks, 0);
  CHECK_EQ(g.holder, 0);
}

TEST(core_lock_null_call_takes_nothing) {
  reset(true, 0);
  CHECK_EQ((int)coreLockRun(kOps, nullptr), (int)CORE_LOCK_TAKE);
  CHECK_EQ(g.log, std::string(""));
  CHECK_EQ(g.locks, 0);
}

// Review L2: the already-holder case reached for real, by nesting. The
// inner run finds this task holding the lock the outer run took, so it must
// call without locking again (a second lock would hang: the mutex is not
// recursive), and the outer run still releases it exactly once.
namespace {
CoreLockPlan g_innerPlan = CORE_LOCK_TAKE;
void nestedClear() { g_innerPlan = coreLockRun(kOps, fakeDnsClearCache); }
}  // namespace

TEST(core_lock_nested_run_does_not_relock) {
  reset(true, 0);
  g_innerPlan = CORE_LOCK_TAKE;
  CHECK_EQ((int)coreLockRun(kOps, nestedClear), (int)CORE_LOCK_TAKE);
  CHECK_EQ((int)g_innerPlan, (int)CORE_LOCK_HELD);
  CHECK_EQ(g.log, std::string("LCU"));
  CHECK_EQ(g.deadlocks, 0);
  CHECK_EQ(g.asserts, 0);
  CHECK_EQ(g.locks, 1);
  CHECK_EQ(g.unlocks, 1);
  CHECK_EQ(g.holder, 0);
}

// Review N5: an IDE build from a stale build folder ships the RC5 crash with
// every compile-time check green. Every boot clears the DNS cache at its
// first hostname lookup (hostByName()'s statics start false), and a weather
// reading needs one, so "weather arrived, zero clears" can only mean the
// Network library missed the redirect.
TEST(core_lock_redirect_missing_only_after_a_hostname_fetch_with_no_clear) {
  CHECK(!coreLockRedirectMissing(false, 0));   // nothing fetched yet: no evidence
  CHECK(coreLockRedirectMissing(true, 0));     // fetched by name, never cleared
  CHECK(!coreLockRedirectMissing(true, 1));
  CHECK(!coreLockRedirectMissing(false, 3));
  CHECK(!coreLockRedirectMissing(true, 0xFFFFFFFFu));
}
