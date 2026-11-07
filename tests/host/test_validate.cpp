// Host tests for logic/validate: the whole-string input checks that /save,
// /api/config and the form handlers share (CLAUDE.md rule 30, review C5/S10).
#include "minitest.h"
#include "logic/validate.h"
#include <string.h>
#include <string>

static bool dbl(const char* s, double* v = nullptr) {
  double tmp = 0;
  return parseStrictDouble(s, v ? v : &tmp);
}

TEST(strict_double_accepts_plain_numbers) {
  double v = 0;
  CHECK(dbl("45", &v));
  CHECK_EQ(v, 45.0);
  CHECK(dbl("  45.5  ", &v));          // the form handler trimmed; so do we
  CHECK_EQ(v, 45.5);
  CHECK(dbl("-12.25", &v));
  CHECK_EQ(v, -12.25);
  CHECK(dbl("+1.5", &v));
  CHECK_EQ(v, 1.5);
  CHECK(dbl("0", &v));
  CHECK(dbl(".5", &v));
  CHECK_EQ(v, 0.5);
  CHECK(dbl("7.", &v));
  CHECK_EQ(v, 7.0);
}

// The reviewer's table (review-security S10): every one of these was accepted
// by /api/config, which ran toDouble() and a range test and nothing else.
TEST(strict_double_rejects_the_s10_table) {
  const char* bad[] = {"12,34", "abc", "", "12abc", "0x10", "--1", "+", ".",
                       "-", "1e5", "inf", "nan", "1.2.3", "1 2", "\t", "4 5"};
  for (const char* s : bad) {
    if (dbl(s)) minitest::fail(__FILE__, __LINE__, std::string("accepted ") + s);
  }
  CHECK(!dbl(nullptr));
}

TEST(lat_lon_ranges) {
  double v = 0;
  CHECK(parseLat("90", &v));
  CHECK(parseLat("-90", &v));
  CHECK(!parseLat("90.0001", &v));
  CHECK(!parseLat("12,34", &v));
  CHECK(parseLon("-180", &v));
  CHECK(!parseLon("180.5", &v));
  CHECK(!parseLon("abc", &v));
}

TEST(strict_int) {
  long v = 0;
  CHECK(parseStrictInt("250", &v));
  CHECK_EQ(v, 250L);
  CHECK(parseStrictInt(" -5 ", &v));
  CHECK_EQ(v, -5L);
  CHECK(!parseStrictInt("12abc", &v));
  CHECK(!parseStrictInt("1.5", &v));
  CHECK(!parseStrictInt("", &v));
  CHECK(!parseStrictInt("abc", &v));     // toInt() made this 0 -- filter off
  CHECK(!parseStrictInt("99999999999", &v));
  CHECK(!parseStrictInt("-", &v));
  CHECK(!parseStrictInt(nullptr, &v));
}

TEST(strict_bool) {
  CHECK_EQ(parseStrictBool("1"), 1);
  CHECK_EQ(parseStrictBool("true"), 1);
  CHECK_EQ(parseStrictBool("on"), 1);
  CHECK_EQ(parseStrictBool("0"), 0);
  CHECK_EQ(parseStrictBool("false"), 0);
  CHECK_EQ(parseStrictBool("off"), 0);
  CHECK_EQ(parseStrictBool("yes"), -1);   // argBool() turned this into "off"
  CHECK_EQ(parseStrictBool(""), -1);
  CHECK_EQ(parseStrictBool(nullptr), -1);
}

TEST(mqtt_uri_redaction) {
  char out[96];
  mqttUriRedact("mqtt://u:p@broker:1883", out, sizeof(out));
  CHECK_EQ((const char*)out, "mqtt://broker:1883");
  mqttUriRedact("mqtt://broker:1883", out, sizeof(out));
  CHECK_EQ((const char*)out, "mqtt://broker:1883");
  mqttUriRedact("mqtt://u:p@ss@broker:1883", out, sizeof(out));   // '@' in the password
  CHECK_EQ((const char*)out, "mqtt://broker:1883");
  mqttUriRedact("", out, sizeof(out));
  CHECK_EQ((const char*)out, "");
  char tiny[8];
  mqttUriRedact("mqtt://u:p@broker:1883", tiny, sizeof(tiny));      // truncates, terminates
  CHECK_EQ(strlen(tiny), (size_t)7);
}

// Rule 14 through the API door: GET returns the redacted URI, a client that
// edits one unrelated field and posts the whole document back must not erase
// the stored broker credentials.
TEST(mqtt_uri_decision_keeps_credentials) {
  const char* stored = "mqtt://u:p@broker:1883";
  CHECK_EQ(mqttUriDecide(stored, "mqtt://broker:1883"), MQTT_URI_KEEP);
  CHECK_EQ(mqttUriDecide(stored, ""), MQTT_URI_KEEP);
  CHECK_EQ(mqttUriDecide(stored, "-"), MQTT_URI_CLEAR);
  CHECK_EQ(mqttUriDecide(stored, "mqtt://x:y@other:1883"), MQTT_URI_SET);
  CHECK_EQ(mqttUriDecide(stored, "http://broker"), MQTT_URI_INVALID);
  CHECK_EQ(mqttUriDecide("", "mqtt://broker:1883"), MQTT_URI_SET);
  std::string longUri = "mqtt://" + std::string(AR_URL_MAX, 'a');
  CHECK_EQ(mqttUriDecide("", longUri.c_str()), MQTT_URI_INVALID);
}

TEST(url_and_secret_lengths) {
  CHECK(httpUrlValid("http://feeder.example:8080/data/aircraft.json"));
  CHECK(httpUrlValid("https://x"));
  CHECK(!httpUrlValid("ftp://x"));
  CHECK(!httpUrlValid("http://"));
  CHECK(!httpUrlValid(""));
  std::string longUrl = "http://" + std::string(AR_URL_MAX, 'a');
  CHECK(!httpUrlValid(longUrl.c_str()));
  CHECK(!httpUrlValid("http://a b"));         // no spaces or controls in a URL
  CHECK(!httpUrlValid("http://a\nb"));

  CHECK(!wifiSsidValid(""));
  CHECK(wifiSsidValid(std::string(AR_SSID_MAX, 's').c_str()));
  CHECK(!wifiSsidValid(std::string(AR_SSID_MAX + 1, 's').c_str()));
  CHECK(wifiPassValid(""));                    // blank = keep, decided by the caller
  CHECK(wifiPassValid(std::string(AR_WIFI_PASS_MAX, 'p').c_str()));
  CHECK(!wifiPassValid(std::string(AR_WIFI_PASS_MAX + 1, 'p').c_str()));

  CHECK(!panelPassValid("short7!"));
  CHECK(panelPassValid("eight888"));
  CHECK(panelPassValid(std::string(AR_PPASS_MAX, 'k').c_str()));
  CHECK(!panelPassValid(std::string(AR_PPASS_MAX + 1, 'k').c_str()));
  CHECK(!panelPassValid(nullptr));
}

static uint32_t ip(const char* s) {
  uint32_t v = 0;
  CHECK(parseIpv4(s, &v));
  return v;
}

TEST(ipv4_parse) {
  uint32_t v = 0;
  CHECK(parseIpv4("192.0.2.10", &v));
  CHECK_EQ(v, (uint32_t)0xC000020A);
  CHECK(parseIpv4("0.0.0.0", &v));              // parses; the policy rejects it
  CHECK(!parseIpv4("256.1.1.1", &v));
  CHECK(!parseIpv4("1.2.3", &v));
  CHECK(!parseIpv4("1.2.3.4.5", &v));
  CHECK(parseIpv4(" 192.0.2.1 ", &v));          // surrounding space is trimmed
  CHECK(!parseIpv4("01.2.3.4", &v));            // octal-looking: refuse
  CHECK(!parseIpv4("1..3.4", &v));
  CHECK(!parseIpv4("a.b.c.d", &v));
  CHECK(!parseIpv4("", &v));
  CHECK(!parseIpv4(nullptr, &v));
}

TEST(netmask_contiguity) {
  CHECK(netmaskValid(ip("255.255.255.0")));
  CHECK(netmaskValid(ip("255.255.0.0")));
  CHECK(netmaskValid(ip("255.255.255.252")));
  CHECK(!netmaskValid(ip("255.0.255.0")));
  CHECK(!netmaskValid(ip("0.0.0.0")));
  CHECK(!netmaskValid(ip("255.255.255.255")));
}

// C13: 0.0.0.0 used to be accepted and rebooted the panel off the network.
TEST(static_ip_policy) {
  const uint32_t mk = ip("255.255.255.0");
  CHECK_EQ(staticIpCheck(ip("192.0.2.10"), ip("192.0.2.1"), mk, 0, false), STATIC_IP_OK);
  CHECK_EQ(staticIpCheck(ip("192.0.2.10"), ip("192.0.2.1"), mk, ip("192.0.2.53"), true),
           STATIC_IP_OK);
  CHECK_EQ(staticIpCheck(ip("0.0.0.0"), ip("192.0.2.1"), mk, 0, false), STATIC_IP_BAD_ADDR);
  CHECK_EQ(staticIpCheck(ip("192.0.2.0"), ip("192.0.2.1"), mk, 0, false), STATIC_IP_BAD_ADDR);
  CHECK_EQ(staticIpCheck(ip("192.0.2.255"), ip("192.0.2.1"), mk, 0, false), STATIC_IP_BAD_ADDR);
  CHECK_EQ(staticIpCheck(ip("127.0.0.5"), ip("127.0.0.1"), mk, 0, false), STATIC_IP_BAD_ADDR);
  CHECK_EQ(staticIpCheck(ip("224.0.0.5"), ip("224.0.0.1"), mk, 0, false), STATIC_IP_BAD_ADDR);
  CHECK_EQ(staticIpCheck(ip("192.0.2.10"), ip("192.0.2.1"), ip("0.0.0.0"), 0, false),
           STATIC_IP_BAD_MASK);
  CHECK_EQ(staticIpCheck(ip("192.0.2.10"), ip("198.51.100.1"), mk, 0, false), STATIC_IP_BAD_GW);
  CHECK_EQ(staticIpCheck(ip("192.0.2.10"), ip("192.0.2.10"), mk, 0, false), STATIC_IP_BAD_GW);
  CHECK_EQ(staticIpCheck(ip("192.0.2.10"), ip("192.0.2.1"), mk, ip("0.0.0.0"), true),
           STATIC_IP_BAD_DNS);
}

// S12: "1" used to be accepted as the password guarding /update.
TEST(panel_password_decisions) {
  CHECK_EQ(panelPassDecideWeb(""), PPASS_KEEP);
  CHECK_EQ(panelPassDecideWeb(nullptr), PPASS_KEEP);
  CHECK_EQ(panelPassDecideWeb("-"), PPASS_CLEAR);
  CHECK_EQ(panelPassDecideWeb("1"), PPASS_INVALID);
  CHECK_EQ(panelPassDecideWeb("seven77"), PPASS_INVALID);
  CHECK_EQ(panelPassDecideWeb("eight888"), PPASS_SET);
  CHECK_EQ(panelPassDecideWeb("with space ok"), PPASS_SET);
  CHECK_EQ(panelPassDecideWeb(std::string(AR_PPASS_MAX + 1, 'k').c_str()), PPASS_INVALID);
  CHECK_EQ(panelPassDecideWeb("eight888\r\nX-Injected: 1"), PPASS_INVALID);
  CHECK_EQ(panelPassDecideWeb("eight\x7f" "888"), PPASS_INVALID);
  CHECK_EQ(panelPassDecideWeb("eight\xc3\xa9" "888"), PPASS_INVALID);   // non-ASCII
  CHECK_EQ(panelPassDecidePanel(""), PPASS_CLEAR);
  CHECK_EQ(panelPassDecidePanel("abc"), PPASS_INVALID);
  CHECK_EQ(panelPassDecidePanel("abcdefgh"), PPASS_SET);
  CHECK(!panelPassValid("tab\there1"));
}

// C13 through the form: the strings /net receives.
TEST(static_ip_form) {
  CHECK_EQ(staticIpFormCheck("192.0.2.10", "192.0.2.1", "255.255.255.0", ""), STATIC_IP_OK);
  CHECK_EQ(staticIpFormCheck(" 192.0.2.10 ", "192.0.2.1", "255.255.255.0", "192.0.2.53"),
           STATIC_IP_OK);
  CHECK_EQ(staticIpFormCheck("0.0.0.0", "192.0.2.1", "255.255.255.0", ""), STATIC_IP_BAD_ADDR);
  CHECK_EQ(staticIpFormCheck("192.0.2.10", "192.0.2.1", "255.0.255.0", ""), STATIC_IP_BAD_MASK);
  CHECK_EQ(staticIpFormCheck("192.0.2.10", "198.51.100.1", "255.255.255.0", ""), STATIC_IP_BAD_GW);
  CHECK_EQ(staticIpFormCheck("192.0.2.10", "192.0.2.1", "255.255.255.0", "0.0.0.0"),
           STATIC_IP_BAD_DNS);
  CHECK_EQ(staticIpFormCheck("192.0.2", "192.0.2.1", "255.255.255.0", ""), STATIC_IP_BAD_FORMAT);
  CHECK_EQ(staticIpFormCheck("192.0.2.10", "192.0.2.1", "255.255.255.0", "x"),
           STATIC_IP_BAD_FORMAT);
  CHECK_EQ(staticIpFormCheck(nullptr, "192.0.2.1", "255.255.255.0", nullptr),
           STATIC_IP_BAD_FORMAT);
  for (StaticIpResult r : {STATIC_IP_BAD_ADDR, STATIC_IP_BAD_MASK, STATIC_IP_BAD_GW,
                           STATIC_IP_BAD_DNS, STATIC_IP_BAD_FORMAT})
    CHECK(strlen(staticIpResultText(r)) > 0);
}

// R2-S5: credentials in the feeder URL are never echoed, and the redacted
// echo coming back is not a change (rule 14).
TEST(feed_url_redaction) {
  char out[AR_URL_MAX + 1];
  httpUrlRedact("http://u:p@feeder.example:8080/data/aircraft.json", out, sizeof(out));
  CHECK_EQ(std::string(out), std::string("http://feeder.example:8080/data/aircraft.json"));
  httpUrlRedact("https://user@h/x", out, sizeof(out));
  CHECK_EQ(std::string(out), std::string("https://h/x"));
  httpUrlRedact("http://u:p@ss@h:1/x", out, sizeof(out));         // '@' in the password
  CHECK_EQ(std::string(out), std::string("http://h:1/x"));
  httpUrlRedact("http://h/x?to=a@b", out, sizeof(out));           // '@' after the host is not userinfo
  CHECK_EQ(std::string(out), std::string("http://h/x?to=a@b"));
  httpUrlRedact("http://h:8080", out, sizeof(out));
  CHECK_EQ(std::string(out), std::string("http://h:8080"));
  httpUrlRedact("http://u:p@h", out, sizeof(out));               // no path at all
  CHECK_EQ(std::string(out), std::string("http://h"));
  httpUrlRedact(nullptr, out, sizeof(out));
  CHECK_EQ(std::string(out), std::string(""));
  char tiny[10];
  httpUrlRedact("http://u:p@feeder.example/x", tiny, sizeof(tiny));
  CHECK_EQ(strlen(tiny), (size_t)9);                             // truncates, terminates
  CHECK(!strstr(tiny, "u:p"));
}

// R3-S5. HTTPClient::beginInternal ends the authority at the first '/' only
// and takes everything before the first '@' in it as credentials. The
// redaction ended it at '?' or '#' as well, so a password holding either was
// SENT as credentials and SHOWN verbatim. Redact what the consumer sends.
TEST(feed_url_redaction_ends_the_authority_where_httpclient_does) {
  char out[AR_URL_MAX + 1];
  httpUrlRedact("http://u:p?x@h/x", out, sizeof(out));
  CHECK_EQ(std::string(out), std::string("http://h/x"));
  httpUrlRedact("http://u:p#x@h/x", out, sizeof(out));
  CHECK_EQ(std::string(out), std::string("http://h/x"));
  // With no '/' at all the whole rest is authority to HTTPClient, '?' or not.
  httpUrlRedact("http://h?to=a@b", out, sizeof(out));
  CHECK_EQ(std::string(out), std::string("http://b"));
  // The console's "re-enter user:pass" hint shows exactly when this hides some.
  CHECK(httpUrlHasUserinfo("http://u:p@h/x"));
  CHECK(httpUrlHasUserinfo("http://u:p?x@h/x"));
  CHECK(!httpUrlHasUserinfo("http://h/x?to=a@b"));
  CHECK(!httpUrlHasUserinfo("http://h:8080"));
  CHECK(!httpUrlHasUserinfo(""));
  CHECK(!httpUrlHasUserinfo(nullptr));
}

TEST(feed_url_decision_keeps_credentials) {
  const char* stored = "http://u:p@feeder.example:8080/data/aircraft.json";
  CHECK_EQ(feedUrlDecide(stored, "http://feeder.example:8080/data/aircraft.json"), FEED_URL_KEEP);
  CHECK_EQ(feedUrlDecide(stored, " http://feeder.example:8080/data/aircraft.json "), FEED_URL_KEEP);
  CHECK_EQ(feedUrlDecide(stored, "http://other:8080/data/aircraft.json"), FEED_URL_SET);
  CHECK_EQ(feedUrlDecide(stored, "http://x:y@feeder.example:8080/data/aircraft.json"), FEED_URL_SET);
  CHECK_EQ(feedUrlDecide(stored, ""), FEED_URL_INVALID);
  CHECK_EQ(feedUrlDecide(stored, "ftp://h"), FEED_URL_INVALID);
  CHECK_EQ(feedUrlDecide("http://h/a", "http://h/a"), FEED_URL_KEEP);
  CHECK_EQ(feedUrlDecide(nullptr, "http://h/a"), FEED_URL_SET);
  CHECK_EQ(feedUrlDecide(stored, nullptr), FEED_URL_INVALID);
}

// R3-S4. Only the redacted echo may mean KEEP. An exact match WITH the
// credentials used to keep too, and since KEEP and SET answer differently
// without a password (303 against 403, unthrottled), the console was an
// oracle for the feeder's user:pass. A submission carrying credentials is a
// change like any other, right or wrong, so both answers must be the same.
TEST(feed_url_exact_credentials_are_not_an_oracle) {
  const char* stored = "http://u:p@h/x";
  CHECK_EQ(feedUrlDecide(stored, "http://u:p@h/x"), feedUrlDecide(stored, "http://u:q@h/x"));
  CHECK_EQ(feedUrlDecide(stored, "http://u:p@h/x"), FEED_URL_SET);
  CHECK_EQ(feedUrlDecide(stored, " http://u:p@h/x "), FEED_URL_SET);
  CHECK_EQ(feedUrlDecide(stored, "http://h/x"), FEED_URL_KEEP);    // the echo still keeps
}

// --- review R2-S11: the touchscreen path ------------------------------------
TEST(panel_feeder_entry_is_normalised_and_checked) {
  char out[AR_URL_MAX + 1];
  CHECK(feedUrlFromPanel("192.0.2.5:8080/data/aircraft.json", out, sizeof(out)));
  CHECK(!strcmp(out, "http://192.0.2.5:8080/data/aircraft.json"));
  CHECK(feedUrlFromPanel("  https://feeder.example/data/aircraft.json \n", out, sizeof(out)));
  CHECK(!strcmp(out, "https://feeder.example/data/aircraft.json"));
  CHECK(!feedUrlFromPanel("", out, sizeof(out)));
  CHECK(!strcmp(out, ""));
  CHECK(!feedUrlFromPanel("   ", out, sizeof(out)));
  CHECK(!feedUrlFromPanel("http://", out, sizeof(out)));
  CHECK(!feedUrlFromPanel("http://feeder example/", out, sizeof(out)));
  CHECK(!feedUrlFromPanel(nullptr, out, sizeof(out)));
}

// Review S-L4. The panel's feeder editor showed the stored URL verbatim,
// user:pass included, and /screen.bmp is open while no password is set. It
// now opens on the redacted form, so that form coming back is a KEEP (rule
// 14, the same echo rule as /api/config, R2-S5): saving it unchanged must
// never replace the stored credentials with nothing.
TEST(panel_feeder_redacted_echo_keeps_the_credentials) {
  const char* stored = "http://u:p@feeder.example:8080/data/aircraft.json";
  char out[AR_URL_MAX + 1];
  CHECK_EQ(feedUrlDecidePanel(stored, "http://feeder.example:8080/data/aircraft.json",
                              out, sizeof(out)), FEED_URL_KEEP);
  CHECK_EQ(feedUrlDecidePanel(stored, "  http://feeder.example:8080/data/aircraft.json ",
                              out, sizeof(out)), FEED_URL_KEEP);
  // the panel adds http:// to a bare host, and then it is the same echo
  CHECK_EQ(feedUrlDecidePanel(stored, "feeder.example:8080/data/aircraft.json",
                              out, sizeof(out)), FEED_URL_KEEP);
  // a change is a SET, credentials typed again or not
  CHECK_EQ(feedUrlDecidePanel(stored, "http://u:q@feeder.example:8080/data/aircraft.json",
                              out, sizeof(out)), FEED_URL_SET);
  CHECK(!strcmp(out, "http://u:q@feeder.example:8080/data/aircraft.json"));
  CHECK_EQ(feedUrlDecidePanel(stored, "feeder.example:9090/data/aircraft.json",
                              out, sizeof(out)), FEED_URL_SET);
  CHECK(!strcmp(out, "http://feeder.example:9090/data/aircraft.json"));
  CHECK_EQ(feedUrlDecidePanel(stored, "", out, sizeof(out)), FEED_URL_INVALID);
  CHECK_EQ(feedUrlDecidePanel(stored, "http://", out, sizeof(out)), FEED_URL_INVALID);
  CHECK_EQ(feedUrlDecidePanel(stored, nullptr, out, sizeof(out)), FEED_URL_INVALID);
  // without credentials there is nothing to keep: the entry is the entry
  const char* plain = "http://feeder.example:8080/data/aircraft.json";
  CHECK_EQ(feedUrlDecidePanel(plain, plain, out, sizeof(out)), FEED_URL_SET);
  CHECK(!strcmp(out, plain));
  CHECK_EQ(feedUrlDecidePanel(nullptr, plain, out, sizeof(out)), FEED_URL_SET);
  CHECK_EQ(feedUrlDecidePanel("", plain, out, sizeof(out)), FEED_URL_SET);
}

// The reviewer's case: longer than the feeder job's buffer, stored, then cut.
TEST(panel_feeder_entry_respects_the_length_cap) {
  char out[AR_URL_MAX + 1];
  std::string host(AR_URL_MAX - 7, 'a');          // exactly AR_URL_MAX with "http://"
  CHECK(feedUrlFromPanel(host.c_str(), out, sizeof(out)));
  CHECK_EQ(strlen(out), (size_t)AR_URL_MAX);
  host += "a";
  CHECK(!feedUrlFromPanel(host.c_str(), out, sizeof(out)));
  std::string longUrl = "http://" + std::string(200, 'b');
  CHECK(!feedUrlFromPanel(longUrl.c_str(), out, sizeof(out)));
  char tiny[8];
  CHECK(!feedUrlFromPanel("feeder.example", tiny, sizeof(tiny)));   // never overruns `out`
  CHECK(!strcmp(tiny, ""));
}

TEST(panel_mqtt_entry_clears_sets_or_refuses) {
  CHECK_EQ(mqttUriDecidePanel(""), MQTT_URI_CLEAR);
  CHECK_EQ(mqttUriDecidePanel("  "), MQTT_URI_CLEAR);
  CHECK_EQ(mqttUriDecidePanel("-"), MQTT_URI_CLEAR);
  CHECK_EQ(mqttUriDecidePanel(nullptr), MQTT_URI_CLEAR);
  CHECK_EQ(mqttUriDecidePanel("mqtt://192.0.2.9:1883"), MQTT_URI_SET);
  CHECK_EQ(mqttUriDecidePanel(" mqtt://u:p@broker.example "), MQTT_URI_SET);
  CHECK_EQ(mqttUriDecidePanel("http://broker.example"), MQTT_URI_INVALID);
  CHECK_EQ(mqttUriDecidePanel("mqtt://broker example"), MQTT_URI_INVALID);
  const std::string longUri = "mqtt://" + std::string(200, 'c');
  CHECK_EQ(mqttUriDecidePanel(longUri.c_str()), MQTT_URI_INVALID);
}

// Review S-L1. 0,0 is what an erased device has (AR_DEFAULT_LAT/LON), and
// the first run reads it as "no location". /save and /api/config accepted it
// from any LAN client while no password was set, parking the panel on the
// location step at the next boot. A MOVE to 0,0 is refused; a request that
// leaves an already-unset location unset changes nothing and is not.
TEST(home_location_set_and_moves) {
  CHECK(!homeLocationSet(AR_DEFAULT_LAT, AR_DEFAULT_LON));   // review C-L3
  CHECK(!homeLocationSet(0.0, 0.0));
  CHECK(!homeLocationSet(-0.0, 0.0));
  CHECK(!homeLocationSet(0.0, -0.0));
  CHECK(!homeLocationSet(91.0, 12.0));      // and nothing off the globe
  CHECK(!homeLocationSet(12.0, 1REDACTED);
  CHECK(homeLocationSet(0.0, 12.5));        // the equator is a place
  CHECK(homeLocationSet(12.5, 0.0));        // so is the prime meridian
  CHECK(homeLocationSet(1e-7, 0.0));
  // moves: from a real place
  CHECK(!homeMoveAllowed(12.5, -45.25, 0.0, 0.0));
  CHECK(!homeMoveAllowed(12.5, 0.0, 0.0, 0.0));      // lat=0 alone makes 0,0
  CHECK(!homeMoveAllowed(0.0, -45.25, -0.0, 0.0));
  CHECK(homeMoveAllowed(12.5, -45.25, 13.0, -45.25));
  CHECK(homeMoveAllowed(12.5, -45.25, 12.5, -45.25));  // unchanged
  // from no location: anything real, or staying unset
  CHECK(homeMoveAllowed(0.0, 0.0, 12.5, -45.25));
  CHECK(homeMoveAllowed(0.0, 0.0, 0.0, 0.0));
  CHECK(homeMoveAllowed(0.0, 0.0, -0.0, 0.0));
}

// The same through the parsers the handlers use, with wrong input as well
// as empty input (rule 30's lesson): every spelling of zero is still 0,0.
TEST(home_zero_spellings_are_not_a_location) {
  const char* zeros[] = {"0", "-0", "+0", "0.0", "00", "0.", " 0 ", "-0.000"};
  for (const char* z : zeros) {
    double la = 9, lo = 9;
    CHECK(parseLat(z, &la));
    CHECK(parseLon(z, &lo));
    CHECK(!homeMoveAllowed(12.5, -45.25, la, lo));
  }
}
