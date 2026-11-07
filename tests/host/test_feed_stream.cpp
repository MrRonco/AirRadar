// Host tests for logic/json_walk and logic/feed_policy (B8: security review
// C7 -- a busy sky overflowed the 64 KB document, and the overflow fell back
// to the cloud, sending the home coordinates to a third party).
#include <string.h>
#include <string>
#include "minitest.h"
#include "logic/json_walk.h"
#include "config.h"
#include "logic/feed_policy.h"

// Feed `s` to a finder; return the result and how many bytes it consumed.
static JsonScan scan(const std::string& s, size_t* used = nullptr, uint8_t* which = nullptr,
                     size_t maxBytes = 8192) {
  JsonKeyFinder f;
  jsonKeyFinderInit(f, maxBytes);
  size_t i = 0;
  JsonScan r = JSCAN_MORE;
  while (r == JSCAN_MORE) r = jsonKeyFinderFeed(f, i < s.size() ? (unsigned char)s[i++] : -1);
  if (used) *used = i;
  if (which) *which = f.which;
  return r;
}

TEST(json_finds_readsb_and_airplaneslive_arrays) {
  size_t used = 0;
  uint8_t which = 0;
  const std::string readsb = "{ \"now\" : 1.5,\n  \"messages\" : 9,\n  \"aircraft\" : [\n{\"hex\":";
  CHECK_EQ((int)scan(readsb, &used, &which), (int)JSCAN_FOUND);
  CHECK_EQ(readsb[used - 1], '[');
  CHECK_EQ((int)which, 1);
  const std::string live = "{\"ac\":[{\"hex\":\"abc123\"}],\"msg\":\"No error\"}";
  CHECK_EQ((int)scan(live, &used, &which), (int)JSCAN_FOUND);
  CHECK_EQ(used, (size_t)7);
  CHECK_EQ((int)which, 2);
}

TEST(json_finder_ignores_lookalikes) {
  // A nested "ac", a string VALUE "aircraft", an escaped quote, a key that
  // only starts the same: none of them is the array.
  const std::string tricky =
      "{\"meta\":{\"ac\":[1,2]},\"note\":\"aircraft\",\"q\":\"\\\"ac\\\":[\","
      "\"aircrafts\":[3],\"ac\":null,\"x\":[{\"aircraft\":[]}],\"aircraft\":[";
  size_t used = 0;
  CHECK_EQ((int)scan(tricky, &used), (int)JSCAN_FOUND);
  CHECK_EQ(used, tricky.size());
}

TEST(json_finder_fails_cleanly) {
  CHECK_EQ((int)scan(""), (int)JSCAN_FAIL);                          // EOF
  CHECK_EQ((int)scan("[1,2,3]"), (int)JSCAN_FAIL);                   // not an object
  CHECK_EQ((int)scan("<html>"), (int)JSCAN_FAIL);
  CHECK_EQ((int)scan("{\"aircraft\":{}}"), (int)JSCAN_FAIL);         // not an array
  CHECK_EQ((int)scan("{\"now\":1}"), (int)JSCAN_FAIL);               // root closed
  CHECK_EQ((int)scan("{\"now\":1,"), (int)JSCAN_FAIL);               // truncated
  // An endless ignored prefix is cut off at maxBytes, not read forever.
  std::string big = "{\"pad\":\"" + std::string(10000, 'x') + "\",\"aircraft\":[";
  size_t used = 0;
  CHECK_EQ((int)scan(big, &used, nullptr, 4096), (int)JSCAN_FAIL);
  CHECK(used <= 4097);
  CHECK_EQ((int)scan(big, &used, nullptr, 20000), (int)JSCAN_FOUND);
  // Whitespace, and a long key that overflows the buffer, are harmless.
  CHECK_EQ((int)scan(" \t\r\n{ \"" + std::string(40, 'k') + "\" : 1 , \"ac\" : [ "),
           (int)JSCAN_FOUND);
}

TEST(json_separators) {
  CHECK_EQ((int)jsonFirstFeed(' ', false), (int)JSEP_MORE);
  CHECK_EQ((int)jsonFirstFeed('\n', false), (int)JSEP_MORE);
  CHECK_EQ((int)jsonFirstFeed(']', false), (int)JSEP_END);          // []
  CHECK_EQ((int)jsonFirstFeed(']', true), (int)JSEP_BAD);           // [{..},]
  CHECK_EQ((int)jsonFirstFeed('{', false), (int)JSEP_NEXT);
  CHECK_EQ((int)jsonFirstFeed('1', false), (int)JSEP_BAD);          // not an object
  CHECK_EQ((int)jsonFirstFeed(-1, false), (int)JSEP_BAD);
  CHECK_EQ((int)jsonSepFeed('\t'), (int)JSEP_MORE);
  CHECK_EQ((int)jsonSepFeed(','), (int)JSEP_NEXT);
  CHECK_EQ((int)jsonSepFeed(']'), (int)JSEP_END);
  CHECK_EQ((int)jsonSepFeed('{'), (int)JSEP_BAD);
  CHECK_EQ((int)jsonSepFeed(-1), (int)JSEP_BAD);
}

TEST(feed_cloud_only_when_local_unreachable) {
  // C7: a body we could not use is NOT a reason to send the home position out.
  CHECK_EQ((int)feedAfterLocal(FEED_BAD_BODY, true, false), (int)FEEDN_FAIL);
  CHECK_EQ((int)feedAfterLocal(FEED_BAD_BODY, false, false), (int)FEEDN_FAIL);
  CHECK_EQ((int)feedAfterLocal(FEED_BAD_BODY, true, true), (int)FEEDN_FAIL);
  CHECK_EQ((int)feedAfterLocal(FEED_OK, true, false), (int)FEEDN_DONE);
  CHECK_EQ((int)feedAfterLocal(FEED_HTTP_ERROR, true, false), (int)FEEDN_TRY_ALT);
  CHECK_EQ((int)feedAfterLocal(FEED_HTTP_ERROR, true, true), (int)FEEDN_TRY_CLOUD);
  CHECK_EQ((int)feedAfterLocal(FEED_HTTP_ERROR, false, false), (int)FEEDN_TRY_CLOUD);
  CHECK_EQ((int)feedAfterLocal(FEED_UNREACHABLE, true, false), (int)FEEDN_TRY_ALT);
  CHECK_EQ((int)feedAfterLocal(FEED_UNREACHABLE, false, false), (int)FEEDN_TRY_CLOUD);
}

TEST(feed_outcome_from_http_code) {
  CHECK_EQ((int)feedOutcomeFromCode(200, FPE_OK), (int)FEED_OK);
  CHECK_EQ((int)feedOutcomeFromCode(200, FPE_TRUNCATED), (int)FEED_BAD_BODY);
  CHECK_EQ((int)feedOutcomeFromCode(404, FPE_OK), (int)FEED_HTTP_ERROR);
  CHECK_EQ((int)feedOutcomeFromCode(503, FPE_OK), (int)FEED_HTTP_ERROR);
  CHECK_EQ((int)feedOutcomeFromCode(-1, FPE_OK), (int)FEED_UNREACHABLE);
  CHECK_EQ((int)feedOutcomeFromCode(-11, FPE_OK), (int)FEED_UNREACHABLE);
  CHECK_EQ((int)feedOutcomeFromCode(0, FPE_OK), (int)FEED_UNREACHABLE);
}

// ---- R2-C4 ----

// A 200 with no aircraft array is most often the wrong page of the right
// host -- one of /data/ and /tar1090/data/ -- which is exactly what the
// alternate path exists for. rc1 lumped it in with every bad body and tried
// neither. It still never reaches the cloud: the feeder answered.
TEST(feed_not_a_feed_tries_the_alternate_never_the_cloud) {
  CHECK_EQ((int)feedOutcomeFromCode(200, FPE_NO_ARRAY), (int)FEED_NOT_A_FEED);
  CHECK_EQ((int)feedAfterLocal(FEED_NOT_A_FEED, true, false), (int)FEEDN_TRY_ALT);
  CHECK_EQ((int)feedAfterLocal(FEED_NOT_A_FEED, false, false), (int)FEEDN_FAIL);
  CHECK_EQ((int)feedAfterLocal(FEED_NOT_A_FEED, true, true), (int)FEEDN_FAIL);
  // Any other unusable body is the feed itself: the sibling would download
  // the same body again.
  for (FeedParseErr e : {FPE_TRUNCATED, FPE_BAD_ELEMENT, FPE_ELEMENT_TOO_BIG,
                         FPE_BAD_SEPARATOR, FPE_NO_MEMORY})
    CHECK_EQ((int)feedOutcomeFromCode(200, e), (int)FEED_BAD_BODY);
}

// The cloud decision is taken on the whole local pass. Primary 200-wrong-page
// then sibling 404 must stay "the feeder answered", or the alternate attempt
// would be a new road to sending the home position out.
TEST(feed_combined_local_pass_never_launders_a_200_into_the_cloud) {
  CHECK_EQ((int)feedCombineAlt(FEED_NOT_A_FEED, FEED_OK), (int)FEED_OK);
  CHECK_EQ((int)feedCombineAlt(FEED_NOT_A_FEED, FEED_HTTP_ERROR), (int)FEED_NOT_A_FEED);
  CHECK_EQ((int)feedCombineAlt(FEED_NOT_A_FEED, FEED_UNREACHABLE), (int)FEED_NOT_A_FEED);
  CHECK_EQ((int)feedCombineAlt(FEED_NOT_A_FEED, FEED_NOT_A_FEED), (int)FEED_NOT_A_FEED);
  // The sibling WAS the feed and its body is the problem: report that one.
  CHECK_EQ((int)feedCombineAlt(FEED_NOT_A_FEED, FEED_BAD_BODY), (int)FEED_BAD_BODY);
  CHECK_EQ((int)feedCombineAlt(FEED_HTTP_ERROR, FEED_NOT_A_FEED), (int)FEED_NOT_A_FEED);
  CHECK_EQ((int)feedCombineAlt(FEED_UNREACHABLE, FEED_BAD_BODY), (int)FEED_BAD_BODY);
  // Genuinely not there, both times: the cloud may be asked.
  CHECK_EQ((int)feedCombineAlt(FEED_HTTP_ERROR, FEED_HTTP_ERROR), (int)FEED_HTTP_ERROR);
  CHECK_EQ((int)feedCombineAlt(FEED_UNREACHABLE, FEED_HTTP_ERROR), (int)FEED_HTTP_ERROR);
  CHECK_EQ((int)feedAfterLocal(feedCombineAlt(FEED_NOT_A_FEED, FEED_HTTP_ERROR), false, true),
           (int)FEEDN_FAIL);
  CHECK_EQ((int)feedAfterLocal(feedCombineAlt(FEED_UNREACHABLE, FEED_UNREACHABLE), false, true),
           (int)FEEDN_TRY_CLOUD);
}

// An allocation failure is ours, not the body's: rc1 called it
// element_too_big and sent the owner looking at the feeder.
TEST(feed_parse_error_names_and_panel_tokens) {
  CHECK_EQ(feedParseErrName(FPE_NO_MEMORY), "no_memory");
  CHECK_EQ(feedParseErrName(FPE_ELEMENT_TOO_BIG), "element_too_big");
  CHECK_EQ(feedParseErrName(FPE_NO_ARRAY), "no_aircraft_array");
  CHECK_EQ(feedParseErrName((FeedParseErr)200), "?");
  CHECK_EQ(feedPanelToken(FPE_OK), "");
  for (int e = FPE_NO_ARRAY; e <= FPE_NO_MEMORY; e++) {
    const char* t = feedPanelToken((FeedParseErr)e);
    CHECK(t != nullptr && t[0] != 0);
    CHECK(strlen(t) <= AR_FEED_PANEL_TOKEN_MAX);
    for (const char* p = t; *p; p++) CHECK((*p >= 'A' && *p <= 'Z') || *p == ' ');
  }
  // Distinct where the owner's next step differs.
  CHECK(strcmp(feedPanelToken(FPE_NO_ARRAY), feedPanelToken(FPE_TRUNCATED)) != 0);
  CHECK(strcmp(feedPanelToken(FPE_ELEMENT_TOO_BIG), feedPanelToken(FPE_NO_MEMORY)) != 0);
  CHECK_EQ(feedPanelToken((FeedParseErr)200), "");
}
