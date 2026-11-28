// Host tests for logic/logo_policy (B5: security review S9, C4).
// v7.3.0 option B took logos off flash, so the /lg/ cap and header tests
// went with the tier: what is left is deciding what one download was.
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
