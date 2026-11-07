// Host tests for logic/mqtt_text: the log form of the broker URI (B11:
// security review C12). Credentials below are obviously synthetic.
#include <string.h>
#include "minitest.h"
#include "logic/mqtt_text.h"
static const char* forLog(const char* uri) {
  static char b[96];
  mqttUriForLog(uri, b, sizeof(b));
  return b;
}

TEST(mqtt_log_never_shows_credentials) {
  CHECK_EQ(forLog("mqtt://user:s3cret@broker.example:1883"), "mqtt://broker.example:1883");
  CHECK_EQ(forLog("mqtt://user:p@ss@word@broker.example"), "mqtt://broker.example");
  CHECK_EQ(forLog("mqtts://u:x@broker.example:8883/path?q=1"), "mqtts://broker.example:8883");
  CHECK_EQ(forLog("http://admin:hunter2@host:99999"), "http://host:99999");
  CHECK_EQ(forLog("mqtt://broker.example"), "mqtt://broker.example");
  CHECK_EQ(forLog("mqtt://[fd00::1]:1883"), "mqtt://[fd00::1]:1883");
  CHECK(strstr(forLog("mqtt://user:s3cret@h:1"), "s3cret") == nullptr);
  CHECK(strstr(forLog("mqtt://user:s3cret@h:1"), "user") == nullptr);
}

TEST(mqtt_log_unparseable_and_hostile) {
  CHECK_EQ(forLog("user:s3cret@broker"), "(unparseable uri)");   // no scheme
  CHECK_EQ(forLog(""), "(unparseable uri)");
  CHECK_EQ(forLog(nullptr), "(unparseable uri)");
  CHECK_EQ(forLog("mq<tt://h"), "?://h");
  CHECK_EQ(forLog("mqtt://ho\nst:1883"), "mqtt://?:1883");
  CHECK_EQ(forLog("mqtt://h:18\x1b""83"), "mqtt://h:?");
  char tiny[8];
  mqttUriForLog("mqtt://broker.example:1883", tiny, sizeof(tiny));
  CHECK_EQ((const char*)tiny, "mqtt://");                         // truncated, terminated
}

