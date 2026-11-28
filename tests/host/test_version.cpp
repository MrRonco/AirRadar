// Host test: every version the firmware announces is AR_VERSION (R2-C6).
// The User-Agent said ESP32-AirRadar/7.2 through the whole 7.3.0 release
// candidate: upstream operators, and anyone reading their logs, saw a version
// the device was not running. It now derives from AR_VERSION, so there is one
// place to change.
#include <string.h>
#include <string>
#include "minitest.h"
#include "config.h"

TEST(user_agent_carries_ar_version) {
  const std::string ua = AR_USER_AGENT;
  const std::string want = std::string("ESP32-AirRadar/") + AR_VERSION + " ";
  CHECK_EQ(ua.compare(0, want.size(), want), 0);
  // The contact URL some keyless APIs insist on (403 without it) survives.
  CHECK(ua.find(AR_REPO_URL) != std::string::npos);
}
