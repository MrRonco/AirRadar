// R3-C4 (web half). /metrics prints airradar_feed_last_parse_error{reason=...}
// from feedParseErrName(), and the README lists the reasons. Three of them
// and "ok" were never executed by a test, so a typo in a label -- which a
// Prometheus alert or a person matching on README text would silently miss
// -- could not fail. Every value, against the README's spelling.
#include "minitest.h"
#include "logic/feed_policy.h"
#include "logic/cloud_gate.h"

TEST(metrics_feed_error_names_match_the_readme) {
  CHECK_EQ(feedParseErrName(FPE_OK), "ok");
  CHECK_EQ(feedParseErrName(FPE_TRUNCATED), "truncated");
  CHECK_EQ(feedParseErrName(FPE_BAD_ELEMENT), "bad_element");
  CHECK_EQ(feedParseErrName(FPE_BAD_SEPARATOR), "bad_separator");
  CHECK_EQ(feedParseErrName(FPE_NO_ARRAY), "no_aircraft_array");
  CHECK_EQ(feedParseErrName(FPE_ELEMENT_TOO_BIG), "element_too_big");
  CHECK_EQ(feedParseErrName(FPE_NO_MEMORY), "no_memory");
}

// Review M4: airradar_cloud_last_failure{reason=...} from cloudFailName(),
// against the README's spelling. An out-of-range value reads "none".
TEST(metrics_cloud_failure_names_match_the_readme) {
  CHECK_EQ(cloudFailName(CF_NONE), "none");
  CHECK_EQ(cloudFailName(CF_TRANSPORT), "transport");
  CHECK_EQ(cloudFailName(CF_HTTP_STATUS), "http_status");
  CHECK_EQ(cloudFailName(CF_FRAMING_REFUSED), "framing_refused");
  CHECK_EQ(cloudFailName(CF_BODY_FRAMING), "body_framing");
  CHECK_EQ(cloudFailName(CF_BODY_BUDGET), "body_budget");
  CHECK_EQ(cloudFailName(CF_PARSE), "parse");
  CHECK_EQ(cloudFailName((CloudFail)200), "none");
}
