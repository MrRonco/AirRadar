// Host tests for logic/json_walk and logic/feed_policy (B8: security review
// C7 -- a busy sky overflowed the 64 KB document, and the overflow fell back
// to the cloud, sending the home coordinates to a third party).
#include <string.h>
#include <string>
#include "minitest.h"
#include "logic/json_walk.h"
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
  CHECK_EQ((int)feedOutcomeFromCode(200, true), (int)FEED_OK);
  CHECK_EQ((int)feedOutcomeFromCode(200, false), (int)FEED_BAD_BODY);
  CHECK_EQ((int)feedOutcomeFromCode(404, false), (int)FEED_HTTP_ERROR);
  CHECK_EQ((int)feedOutcomeFromCode(503, false), (int)FEED_HTTP_ERROR);
  CHECK_EQ((int)feedOutcomeFromCode(-1, false), (int)FEED_UNREACHABLE);
  CHECK_EQ((int)feedOutcomeFromCode(-11, false), (int)FEED_UNREACHABLE);
  CHECK_EQ((int)feedOutcomeFromCode(0, false), (int)FEED_UNREACHABLE);
}
