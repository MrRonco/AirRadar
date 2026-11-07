// Host tests for logic/web_policy: what the console may do while no Web & API
// password exists (review S1, owner decision: refuse, and show a banner).
#include "minitest.h"
#include "logic/web_policy.h"

TEST(dangerous_routes_refused_without_password) {
  const WebRoute deny[] = {WR_UPDATE, WR_FORGET, WR_WIFI, WR_NET, WR_INTEGRATIONS,
                           WR_API_PROBE, WR_HEAPWALK};
  for (WebRoute r : deny) {
    CHECK_EQ(webRoutePolicy(r, false), WEB_DENY_NO_PASSWORD);
    CHECK_EQ(webRoutePolicy(r, true), WEB_ALLOW);
  }
}

TEST(read_only_and_save_routes_unchanged) {
  const WebRoute allow[] = {WR_ROOT, WR_SAVE, WR_API_STATE,
                            WR_API_CONFIG_GET, WR_API_CONFIG_POST,
                            WR_METRICS, WR_STALLS, WR_NOT_FOUND};
  for (WebRoute r : allow) {
    CHECK_EQ(webRoutePolicy(r, false), WEB_ALLOW);
    CHECK_EQ(webRoutePolicy(r, true), WEB_ALLOW);
  }
}

// POST /api/config is allowed as a route, then judged field by field.
TEST(config_fields_that_move_the_device_or_its_login) {
  const char* deny[] = {"ppass", "ssid", "pass", "nstat", "nip", "ngw", "nmask",
                        "ndns", "mqtturi", "mqtten"};
  for (const char* f : deny) {
    if (webFieldPolicy(f, false) != WEB_DENY_NO_PASSWORD)
      minitest::fail(__FILE__, __LINE__, std::string("allowed ") + f);
    CHECK_EQ(webFieldPolicy(f, true), WEB_ALLOW);
  }
  const char* allow[] = {"lat", "lon", "rng", "lbl", "wxen", "units", "clk24",
                         "issen", "logoen", "mapen", "tz", "fcls", "faltlo", "falthi",
                         "watch"};
  for (const char* f : allow) CHECK_EQ(webFieldPolicy(f, false), WEB_ALLOW);
  // Case or padding must not smuggle a field past the list.
  CHECK_EQ(webFieldPolicy("PPASS", false), WEB_DENY_NO_PASSWORD);
  CHECK_EQ(webFieldPolicy(nullptr, false), WEB_ALLOW);
}

// The first password can only come from the touchscreen: no web path may set
// one while none exists, or an attacker sets it and locks the owner out.
TEST(first_password_never_from_the_web) {
  CHECK_EQ(webRoutePolicy(WR_INTEGRATIONS, false), WEB_DENY_NO_PASSWORD);
  CHECK_EQ(webFieldPolicy("ppass", false), WEB_DENY_NO_PASSWORD);
}

// "POST /update with an empty body also reboots" (S1): reboot only after an
// image was actually written, verified and committed in THIS request.
TEST(update_reboots_only_after_a_committed_image) {
  CHECK(!webUpdateShouldReboot(false, false));   // empty body: no upload at all
  CHECK(!webUpdateShouldReboot(true, false));    // began, failed or refused
  CHECK(webUpdateShouldReboot(true, true));
  CHECK(!webUpdateShouldReboot(false, true));    // cannot commit what never began
}

// S5: GET /api/probe had no Origin to check, so <img src=...> on any page made
// the device fetch an attacker-chosen URL. Sec-Fetch-Site is set by the
// browser and cannot be forged by page script.
TEST(sec_fetch_site_rejects_cross_and_same_site) {
  CHECK(!webFetchAllowed("cross-site", "no-cors", "image", true));
  CHECK(!webFetchAllowed("same-site", "cors", "empty", false));   // a sibling LAN host
  CHECK(!webFetchAllowed("Cross-Site", "cors", "empty", false));
  CHECK(!webFetchAllowed("bogus", "cors", "empty", true));        // fail closed
  CHECK(!webFetchAllowed("cross-site", "navigate", "document", false));  // form POST
  CHECK(!webFetchAllowed("cross-site", "navigate", "iframe", true));     // framing
  CHECK(webFetchAllowed("same-origin", "cors", "empty", false));
  CHECK(webFetchAllowed("none", "navigate", "document", true));   // typed URL
  CHECK(webFetchAllowed("", "", "", false));                       // curl, scripts
  CHECK(webFetchAllowed(nullptr, nullptr, nullptr, false));
}

// Following a link to the console from another page is a top-level GET
// navigation: it carries no credentials-bearing side effect the guard exists
// for (every GET here is read-only, and framing is refused by header), and
// refusing it would make the console unreachable from a bookmark page.
TEST(cross_site_top_level_navigation_still_opens_the_console) {
  CHECK(webFetchAllowed("cross-site", "navigate", "document", true));
  CHECK(webFetchAllowed("same-site", "navigate", "document", true));
  CHECK(!webFetchAllowed("cross-site", "navigate", nullptr, true));
}

// R2-S4, owner decision: the feeder URL makes the device fetch a URL of the
// caller's choosing on a timer -- the /api/probe primitive, worse. Without a
// password it is refused like Wi-Fi, network and MQTT. The touchscreen can
// still set it.
TEST(feeder_url_needs_a_password) {
  CHECK_EQ(webFieldPolicy("feed", false), WEB_DENY_NO_PASSWORD);
  CHECK_EQ(webFieldPolicy("FEED", false), WEB_DENY_NO_PASSWORD);
  CHECK_EQ(webFieldPolicy("feed", true), WEB_ALLOW);
}

// R2-S6, owner decision: no home position to an unauthenticated client.
TEST(home_privacy_without_password) {
  const WebPrivacy open = webPrivacyFor(false);
  CHECK(!open.homeCoords);
  CHECK(!open.exactDistance);
  CHECK(!open.bearing);
  CHECK_EQ(webDistanceShown(23.04, open), 23.0);
  CHECK_EQ(webDistanceShown(23.5, open), 24.0);
  CHECK_EQ(webDistanceShown(0.4, open), 0.0);
  CHECK(webDistanceShown(-1.0, open) == -1.0);      // "unknown" sentinel passes through
  // The map around home cannot be redacted, so the mirror needs a password.
  CHECK_EQ(webRoutePolicy(WR_SCREEN, false), WEB_DENY_NO_PASSWORD);
  CHECK_EQ(webRoutePolicy(WR_SCREEN, true), WEB_ALLOW);
}

TEST(full_precision_once_a_password_is_set) {
  const WebPrivacy p = webPrivacyFor(true);
  CHECK(p.homeCoords);
  CHECK(p.exactDistance);
  CHECK(p.bearing);
  CHECK_EQ(webDistanceShown(23.04, p), 23.04);
}

// R3-S3, owner decision 2026-11-07: with no password the web serves no
// aircraft list. Rounding distances (R2-S6) was not enough: the list itself,
// with positions, is the in-range set, and with the receiver's range it puts
// the house inside a circle. Counts stay; every per-aircraft field goes, and
// so does /api/select, whose 200-or-404 answers "is this hex in range?".
TEST(traffic_hidden_without_password) {
  CHECK(!webPrivacyFor(false).traffic);
  CHECK(webPrivacyFor(true).traffic);
  CHECK_EQ(webRoutePolicy(WR_API_SELECT, false), WEB_DENY_NO_PASSWORD);
  CHECK_EQ(webRoutePolicy(WR_API_SELECT, true), WEB_ALLOW);
  // The aggregate views stay open: the console's counters and /metrics.
  CHECK_EQ(webRoutePolicy(WR_API_STATE, false), WEB_ALLOW);
  CHECK_EQ(webRoutePolicy(WR_METRICS, false), WEB_ALLOW);
}

// R3-S6 (partial, cheap). The write limiter is global, so one accepted write
// every 3 s from anyone keeps the owner's passwordless console at 429 -- and
// an /api/config POST carrying no setting at all was accepted AND counted.
// Only a request that names a setting apiCfgApply acts on is a write; the
// rest are answered without touching the limiter. Names are exact, as
// WebServer::hasArg is.
TEST(config_post_counts_as_a_write_only_with_a_setting) {
  const char* apply[] = {"lat", "lon", "rng", "feed", "lbl", "wxen", "units", "clk24",
                         "issen", "logoen", "mapen", "tz", "mqtten", "mqtturi", "fcls",
                         "faltlo", "falthi", "watch"};
  for (const char* k : apply) CHECK(webConfigKeyApplies(k));
  const char* inert[] = {"", "x", "LAT", "lat ", "ok", "version", "ssid", "pass", "ppass",
                         "nstat", "nip"};
  for (const char* k : inert) CHECK(!webConfigKeyApplies(k));
  CHECK(!webConfigKeyApplies(nullptr));
}

// R4-S2: the /api/stalls event list (flush bounding boxes) needs a password.
TEST(stall_events_need_a_password) {
  CHECK(!webPrivacyFor(false).stallEvents);
  CHECK(webPrivacyFor(true).stallEvents);
  CHECK_EQ(webRoutePolicy(WR_STALLS, false), WEB_ALLOW);   // the counts stay open
}
