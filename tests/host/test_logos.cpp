// Host tests for logic/logo_policy (B5: security review S9, C4).
#include <string.h>
#include "minitest.h"
#include "logic/logo_policy.h"

static const size_t kCap = 96 * 1024;

TEST(logo_verdict_needs_a_whole_valid_png) {
  CHECK_EQ((int)logoBodyVerdict(200, 2600, 2600, kCap, PNG_OK), (int)LOGOV_OK);
  CHECK_EQ((int)logoBodyVerdict(200, -1, 2600, kCap, PNG_OK), (int)LOGOV_OK);   // no C-L
  CHECK_EQ((int)logoBodyVerdict(404, 9, 9, kCap, PNG_BAD_SIG), (int)LOGOV_MISS);
  // v7.2.6 called a body of 100+ bytes a logo, whatever it was.
  CHECK_EQ((int)logoBodyVerdict(200, 4000, 2600, kCap, PNG_TRUNCATED), (int)LOGOV_TRANSIENT);
  CHECK_EQ((int)logoBodyVerdict(200, 2600, 2600, kCap, PNG_BAD_SIG), (int)LOGOV_BAD);
  CHECK_EQ((int)logoBodyVerdict(200, 2600, 2600, kCap, PNG_BAD_STRIDE), (int)LOGOV_BAD);
  CHECK_EQ((int)logoBodyVerdict(200, -1, 2600, kCap, PNG_TRUNCATED), (int)LOGOV_BAD);
  CHECK_EQ((int)logoBodyVerdict(200, (int)kCap + 1, 0, kCap, PNG_OK), (int)LOGOV_BAD);   // too big
  CHECK_EQ((int)logoBodyVerdict(200, -1, kCap, kCap, PNG_OK), (int)LOGOV_BAD);           // hit the cap
  CHECK_EQ((int)logoBodyVerdict(200, 50, 50, kCap, PNG_TOO_SHORT), (int)LOGOV_BAD);
  CHECK_EQ((int)logoBodyVerdict(-1, -1, 0, kCap, PNG_TOO_SHORT), (int)LOGOV_TRANSIENT);
  CHECK_EQ((int)logoBodyVerdict(503, -1, 0, kCap, PNG_TOO_SHORT), (int)LOGOV_TRANSIENT);
  CHECK_EQ((int)logoBodyVerdict(200, 10, 20, kCap, PNG_OK), (int)LOGOV_BAD);     // longer than said
}

TEST(logo_fs_cap_costs_one_op_per_gap) {
  CHECK_EQ((int)logoFsNextOp(10, 512, false, false), (int)LOGOFS_NONE);
  CHECK_EQ((int)logoFsNextOp(10, 512, true, false), (int)LOGOFS_SAVE);
  CHECK_EQ((int)logoFsNextOp(512, 512, true, false), (int)LOGOFS_EVICT);
  CHECK_EQ((int)logoFsNextOp(600, 512, true, false), (int)LOGOFS_EVICT);
  CHECK_EQ((int)logoFsNextOp(512, 512, true, true), (int)LOGOFS_SAVE);   // overwrite
  CHECK_EQ((int)logoFsNextOp(512, 512, false, false), (int)LOGOFS_NONE);
  CHECK_EQ((int)logoFsNextOp(0, 0, true, false), (int)LOGOFS_NONE);      // no room at all
}

// Simulate 2,000 distinct airlines (a hostile pack, or years of traffic) at
// one op per gap: the directory never exceeds its cap.
TEST(logo_fs_cap_holds_under_churn) {
  int files = 0, ops = 0, saves = 0;
  const int cap = 512;
  for (int airline = 0; airline < 2000; ) {
    const LogoFsOp op = logoFsNextOp(files, cap, true, false);
    ops++;
    if (op == LOGOFS_EVICT) files--;
    else if (op == LOGOFS_SAVE) { files++; saves++; airline++; }
    CHECK(files <= cap);
    if (ops > 5000) break;
  }
  CHECK_EQ(files, cap);
  CHECK_EQ(saves, 2000);
}

TEST(logo_header_roundtrip_and_rejects) {
  uint8_t h[kLogoHdrBytes];
  logoHdrEncode(h, 2, 46, 0xDEADBEEFu);
  CHECK(h[0] == 'L' && h[1] == 'G' && h[2] == 2 && h[3] == 46);
  CHECK(h[4] == 0xEF && h[7] == 0xDE);
  CHECK(logoHdrMatches(h, 2, 46, 0xDEADBEEFu));
  CHECK(!logoHdrMatches(h, 3, 46, 0xDEADBEEFu));    // recipe bumped
  CHECK(!logoHdrMatches(h, 2, 48, 0xDEADBEEFu));    // size changed
  CHECK(!logoHdrMatches(h, 2, 46, 0xDEADBEEEu));    // pixels damaged
  // A v7.2.6 file starts with pixels: white RGB565 is FF FF.
  uint8_t legacy[kLogoHdrBytes];
  memset(legacy, 0xFF, sizeof(legacy));
  CHECK(!logoHdrMatches(legacy, 2, 46, 0xDEADBEEFu));
}
