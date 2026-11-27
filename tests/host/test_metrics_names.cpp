// R3-C4 (web half). /metrics prints airradar_feed_last_parse_error{reason=...}
// from feedParseErrName(), and the /metrics table in docs/WEB_CONSOLE.md (the
// README's until v7.3.0) lists the reasons. Three of them and "ok" were never
// executed by a test, so a typo in a label -- which a Prometheus alert or a
// person matching on the documented text would silently miss -- could not
// fail. Every value, against the documented spelling. (These first two tests
// compare literals; they read no file.)
#include "minitest.h"
#include "logic/feed_policy.h"
#include "logic/cloud_gate.h"

TEST(metrics_feed_error_names_match_the_docs) {
  CHECK_EQ(feedParseErrName(FPE_OK), "ok");
  CHECK_EQ(feedParseErrName(FPE_TRUNCATED), "truncated");
  CHECK_EQ(feedParseErrName(FPE_BAD_ELEMENT), "bad_element");
  CHECK_EQ(feedParseErrName(FPE_BAD_SEPARATOR), "bad_separator");
  CHECK_EQ(feedParseErrName(FPE_NO_ARRAY), "no_aircraft_array");
  CHECK_EQ(feedParseErrName(FPE_ELEMENT_TOO_BIG), "element_too_big");
  CHECK_EQ(feedParseErrName(FPE_NO_MEMORY), "no_memory");
}

// Review M4: airradar_cloud_last_failure{reason=...} from cloudFailName(),
// against the documented spelling. An out-of-range value reads "none".
TEST(metrics_cloud_failure_names_match_the_docs) {
  CHECK_EQ(cloudFailName(CF_NONE), "none");
  CHECK_EQ(cloudFailName(CF_TRANSPORT), "transport");
  CHECK_EQ(cloudFailName(CF_HTTP_STATUS), "http_status");
  CHECK_EQ(cloudFailName(CF_FRAMING_REFUSED), "framing_refused");
  CHECK_EQ(cloudFailName(CF_BODY_FRAMING), "body_framing");
  CHECK_EQ(cloudFailName(CF_BODY_BUDGET), "body_budget");
  CHECK_EQ(cloudFailName(CF_PARSE), "parse");
  CHECK_EQ(cloudFailName((CloudFail)200), "none");
}

// Code review round 1, M4: the network-task series (rule 45). Their names are
// literals in svc/web.cpp, which no host test links, so they are read from
// the source: each is printed with its TYPE line and listed in the
// /metrics table (docs/WEB_CONSOLE.md since v7.3.0; it was in the README),
// and web.cpp prints no airradar_net_ series that is not here (a typo would
// be a new name a Prometheus alert silently misses). Run from tests/host.
#include <fstream>
#include <sstream>

static std::string slurp(const char* path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

TEST(metrics_net_task_series_match_the_docs) {
  const std::string web = slurp("../../firmware/AirRadar/src/svc/web.cpp");
  const std::string doc = slurp("../../docs/WEB_CONSOLE.md");
  CHECK(web.size() > 1000);
  CHECK(doc.size() > 1000);   // the file exists and is not a stub
  struct Series { const char* name; const char* type; };
  const Series want[] = {
    {"airradar_net_tasks_started_total", "counter"},
    {"airradar_net_spawn_deferred_total", "counter"},
    {"airradar_net_task_stuck_total", "counter"},
    {"airradar_net_tasks_reaped_total", "counter"},
    {"airradar_net_tasks_stuck", "gauge"},
    {"airradar_net_tasks_alive", "gauge"},            // RC10 code review L2
    {"airradar_net_spawn_failed_total", "counter"},   // RC10 security review L-4
    {"airradar_net_spawn_heap_shut_total", "counter"},  // RC10 code review R2-L2
    {"airradar_net_spawn_heap_shut", "gauge"},          // RC10 code review R3-L1
  };
  for (const Series& m : want) {
    const std::string n = m.name;
    if (web.find("# TYPE " + n + " " + m.type + "\\n") == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "web.cpp: no TYPE line for " + n);
    if (web.find("\"" + n + " %lu\\n\"") == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "web.cpp: no sample line for " + n);
    if (doc.find("| `" + n + "` |") == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "docs/WEB_CONSOLE.md: no row for " + n);
  }
  // Nothing else under the prefix.
  for (size_t at = web.find("airradar_net_"); at != std::string::npos;
       at = web.find("airradar_net_", at + 1)) {
    size_t end = at;
    while (end < web.size() && (isalnum((unsigned char)web[end]) || web[end] == '_')) end++;
    const std::string got = web.substr(at, end - at);
    bool known = false;
    for (const Series& m : want) known = known || got == m.name;
    if (!known) minitest::fail(__FILE__, __LINE__, "web.cpp prints an unlisted series: " + got);
  }
}

// Rule 46: the Wi-Fi RX pool series. As above, read from the source: each
// printed with its TYPE line and its sample format, listed in the /metrics
// table in docs/WEB_CONSOLE.md,
// and nothing else under the prefix. The bound is one unlabelled series and
// its reason a fixed set of six (code review L2), each state's label checked
// against that table's spelling of every verdict.
#include "logic/wifi_rxpool.h"
TEST(metrics_wifi_rx_series_match_the_docs) {
  const std::string web = slurp("../../firmware/AirRadar/src/svc/web.cpp");
  const std::string doc = slurp("../../docs/WEB_CONSOLE.md");
  struct Series { const char* name; const char* type; const char* fmt; };
  const Series want[] = {
    {"airradar_wifi_rx_bound", "gauge", " %d\\n"},
    {"airradar_wifi_rx_state", "gauge", "{state=\\\"%s\\\"} %d\\n"},
    {"airradar_wifi_rx_init_error", "gauge", " %ld\\n"},
    {"airradar_wifi_rx_buffers_limit", "gauge", " %lu\\n"},
    {"airradar_wifi_rx_buffers_peak", "gauge", " %lu\\n"},
    {"airradar_wifi_rx_at_limit_ms_total", "counter", " %lu\\n"},
    {"airradar_wifi_rx_full_total", "counter", " %lu\\n"},
    {"airradar_wifi_rx_nomem_total", "counter", " %lu\\n"},
  };
  for (const Series& m : want) {
    const std::string n = m.name;
    if (web.find("# TYPE " + n + " " + m.type + "\\n") == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "web.cpp: no TYPE line for " + n);
    if (web.find("\"" + n + m.fmt + "\"") == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "web.cpp: no sample line for " + n);
    if (doc.find("| `" + n + "` |") == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "docs/WEB_CONSOLE.md: no row for " + n);
  }
  for (size_t at = web.find("airradar_wifi_rx_"); at != std::string::npos;
       at = web.find("airradar_wifi_rx_", at + 1)) {
    size_t end = at;
    while (end < web.size() && (isalnum((unsigned char)web[end]) || web[end] == '_')) end++;
    const std::string got = web.substr(at, end - at);
    bool known = false;
    for (const Series& m : want) known = known || got == m.name;
    if (!known) minitest::fail(__FILE__, __LINE__, "web.cpp prints an unlisted series: " + got);
  }
  const WifiRxVerdict vs[] = {WRX_HOLDS, WRX_DYN, WRX_CSI, WRX_LEN, WRX_LAYOUT, WRX_UNREAD};
  for (WifiRxVerdict v : vs) {
    const std::string tok = std::string("`") + wifiRxVerdictName(v) + "`";
    if (doc.find(tok) == std::string::npos)
      minitest::fail(__FILE__, __LINE__, "docs/WEB_CONSOLE.md: no state " + tok);
  }
}
