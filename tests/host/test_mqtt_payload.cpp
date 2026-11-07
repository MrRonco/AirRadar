// Host tests for logic/mqtt_text: the MQTT payload alphabet (B11).
#include <string.h>
#include "minitest.h"
#include "logic/mqtt_text.h"

TEST(mqtt_payload_alphabet) {
  char b[16];
  CHECK(mqttSafeText("  UAL123  ", b, sizeof(b)));
  CHECK_EQ((const char*)b, "UAL123");
  CHECK(mqttSafeText("<b>X\"Y'</b>", b, sizeof(b)));
  CHECK_EQ((const char*)b, "bXYb");
  CHECK(mqttSafeText("feeder.lan_1-a", b, sizeof(b)));
  CHECK_EQ((const char*)b, "feeder.lan_1-a");
  CHECK(!mqttSafeText("<>\"'&{}", b, sizeof(b)));
  CHECK_EQ((const char*)b, "");
  CHECK(!mqttSafeText(nullptr, b, sizeof(b)));
  CHECK(mqttSafeText("ABCDEFGHIJKLMNOPQRSTUVWXYZ", b, sizeof(b)));
  CHECK_EQ(strlen(b), (size_t)15);
}
