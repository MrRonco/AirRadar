// Host tests for net/feed_stream.h -- the REAL streaming parser, compiled with
// ArduinoJson 6.21.6 from the Arduino library folder the firmware builds with
// (nothing vendored), and the device's own element filter (feedFillFilter).
// test_feed_stream.cpp covers logic/json_walk alone; the round-2 review showed
// the glue between them was never compiled by the suite: commenting out the
// pushback of an element's '{' left everything green (R2-C2).
//
// All data is synthetic: hex a00000+i, positions on a grid at 0 N 10 E.
#include <ArduinoJson.h>
#include <string>
#include "minitest.h"
#include "net/feed_stream.h"

namespace {

// The firmware's StreamByteReader interface, over a string, counting what the
// parser actually consumed: the over-read question is answered by `pos`.
struct StrReader {
  const std::string& s;
  size_t pos = 0;
  explicit StrReader(const std::string& x) : s(x) {}
  int read() { return pos < s.size() ? (unsigned char)s[pos++] : -1; }
  size_t readBytes(char* b, size_t n) {
    size_t i = 0;
    while (i < n && pos < s.size()) b[i++] = s[pos++];
    return i;
  }
};

// A fully populated readsb-shaped record: nested object, arrays, escaped
// quotes, backslashes and braces inside strings, fields the filter drops.
std::string record(int i, bool withSeen = true) {
  char b[1024];
  snprintf(b, sizeof(b),
           "{\"hex\":\"a%05x\",\"type\":\"adsb_icao\",\"flight\":\"TST%04d \","
           "\"alt_baro\":35000,\"alt_geom\":35500,\"gs\":450.1,\"track\":123.4,"
           "\"baro_rate\":-64,\"squawk\":\"1200\",\"category\":\"A3\",\"r\":\"N-TEST\","
           "\"t\":\"B738\",\"lat\":%d.%02d,\"lon\":10.%02d,%s"
           "\"mlat\":[],\"tisb\":[\"a\",\"b\"],"
           "\"lastPosition\":{\"lat\":1,\"lon\":2,\"nic\":8,\"seen_pos\":9},"
           "\"desc\":\"BO\\\"EING \\u0041 7}]37\",\"ownOp\":\"TEST {AIR\\\\LINES} [INC]\","
           "\"year\":\"2001\",\"dbFlags\":0,\"messages\":1234,\"rssi\":-20.1}",
           i, i, (i / 100) % 10, i % 100, i % 100, withSeen ? "\"seen_pos\":0.3," : "");
  return b;
}

std::string feed(int n, const char* key = "aircraft") {
  std::string js = "{ \"now\" : 1.5,\n  \"messages\" : 7,\n  \"";
  js += key;
  js += "\" : [\n";
  for (int i = 0; i < n; i++) {
    if (i) js += ",\n";
    js += record(i, i % 3 != 0);
  }
  js += "\n  ]\n}\n";
  return js;
}

struct Out {
  FeedParseResult r;
  int callbacks = 0;
  int withHexOk = 0;
  size_t consumed = 0;
};

Out run(const std::string& js, size_t elemBytes = 2048, size_t scanMax = 8192) {
  StaticJsonDocument<1024> filter;
  feedFillFilter(filter.to<JsonObject>());
  DynamicJsonDocument elem(elemBytes);
  StrReader rd(js);
  Out o;
  o.r = feedParseArray(rd, elem, filter, scanMax, [&](JsonObject a) {
    o.callbacks++;
    // Every field parsePlane() reads survived the filter, and nothing else did.
    const char* hex = a["hex"] | "";
    bool all = hex[0] == 'a';
    for (const char* k : {"flight", "lat", "lon", "alt_baro", "alt_geom", "gs", "track", "t",
                          "category", "baro_rate", "squawk", "r", "desc", "ownOp", "year",
                          "dbFlags"})
      all = all && a.containsKey(k);
    for (const char* k : {"messages", "rssi", "lastPosition", "mlat", "tisb", "type"})
      all = all && !a.containsKey(k);
    o.withHexOk += all;
  });
  o.consumed = rd.pos;
  return o;
}

}  // namespace

// The claims round 1 made from an uncommitted scratch log, now in the suite.
TEST(feed_stream_any_length_parses_every_element) {
  for (int n : {0, 1, 310, 600, 2000}) {
    const std::string js = feed(n);
    const Out o = run(js);
    CHECK_EQ((int)o.r.err, (int)FPE_OK);
    CHECK_EQ(o.r.elements, n);
    CHECK_EQ(o.callbacks, n);
    CHECK_EQ(o.withHexOk, n);            // filter applied, each field intact
  }
}

// The keep-alive drain (feeder.cpp drainLocal) relies on the parser stopping
// at the array's ']' -- one byte further and the next response is corrupt.
TEST(feed_stream_stops_exactly_after_the_array) {
  const std::string js = feed(600);
  const Out o = run(js);
  CHECK_EQ(o.consumed, js.rfind(']') + 1);
}

TEST(feed_stream_airplaneslive_dialect_and_decoys) {
  const Out a = run("{\"ac\":[" + record(1) + "," + record(2) + "],\"msg\":\"No error\"}");
  CHECK_EQ((int)a.r.err, (int)FPE_OK);
  CHECK_EQ(a.callbacks, 2);
  // Look-alike keys nested, and as a string value, before the real array.
  const Out d = run("{\"meta\":{\"ac\":[1,2],\"aircraft\":[{\"x\":1}]},"
                    "\"note\":\"\\\"aircraft\\\": [\",\"x\":\"ac\",\"ac\":[" + record(3) + "]}");
  CHECK_EQ((int)d.r.err, (int)FPE_OK);
  CHECK_EQ(d.callbacks, 1);
  CHECK_EQ(d.withHexOk, 1);
  const Out e = run("{\"aircraft\":[]}");
  CHECK_EQ((int)e.r.err, (int)FPE_OK);
  CHECK_EQ(e.callbacks, 0);
}

// Every proper prefix of a two-aircraft feed is an error, except the ones that
// already hold the whole array: a truncated body is never a short success.
TEST(feed_stream_every_cut_is_an_error_until_the_array_closes) {
  const std::string js = "{\"aircraft\":[" + record(1) + "," + record(2) + "]}";
  const size_t close = js.rfind(']');
  int wrongOk = 0, wrongErr = 0;
  for (size_t cut = 0; cut < js.size(); cut++) {
    const Out o = run(js.substr(0, cut));
    if (cut <= close) wrongOk += o.r.err == FPE_OK;
    else wrongErr += o.r.err != FPE_OK || o.callbacks != 2;
  }
  CHECK_EQ(wrongOk, 0);
  CHECK_EQ(wrongErr, 0);
  CHECK_EQ((int)run(js.substr(0, close)).r.err, (int)FPE_TRUNCATED);
}

TEST(feed_stream_error_mapping) {
  // An element bigger than its document: the whole feed fails, by design,
  // and is named -- never a silent partial table.
  std::string big = "{\"hex\":\"a00001\",\"lat\":1,\"lon\":10,\"ownOp\":\"" +
                    std::string(4096, 'X') + "\"}";
  Out o = run("{\"aircraft\":[" + record(0) + "," + big + "," + record(2) + "]}");
  CHECK_EQ((int)o.r.err, (int)FPE_ELEMENT_TOO_BIG);
  CHECK_EQ(o.r.elements, 1);
  // A prefix longer than the scan window before the key.
  o = run("{\"pad\":\"" + std::string(9000, 'p') + "\",\"aircraft\":[" + record(0) + "]}");
  CHECK_EQ((int)o.r.err, (int)FPE_NO_ARRAY);
  o = run("<html><body>not a feed</body></html>");
  CHECK_EQ((int)o.r.err, (int)FPE_NO_ARRAY);
  o = run("{\"aircraft\":[" + record(0) + " " + record(1) + "]}");
  CHECK_EQ((int)o.r.err, (int)FPE_BAD_SEPARATOR);
  o = run("{\"aircraft\":[" + record(0) + ",42]}");
  CHECK_EQ((int)o.r.err, (int)FPE_BAD_ELEMENT);
  o = run("{\"aircraft\":[" + record(0) + ",]}");
  CHECK((int)o.r.err != (int)FPE_OK);
  o = run("{\"aircraft\":[" + record(0) + ",");
  CHECK_EQ((int)o.r.err, (int)FPE_TRUNCATED);
}

// The device's budget, against the device's filter: a fully populated record
// must fit the 2 KB element document with room to spare.
TEST(feed_stream_full_record_fits_the_element_budget) {
  StaticJsonDocument<1024> filter;
  feedFillFilter(filter.to<JsonObject>());
  DynamicJsonDocument elem(2048);
  const std::string js = record(7);
  const DeserializationError e = deserializeJson(elem, js, DeserializationOption::Filter(filter));
  CHECK(!e);
  std::printf("    filtered record: %zu B of 2048 (64-bit slots)\n", elem.memoryUsage());
  CHECK(elem.memoryUsage() * 2 <= 2048);
}

// ArduinoJson's JSON parser only ever calls read(), so readBytes() is reached
// by nothing above -- but it is the documented half of the reader interface,
// and a future caller would get the pushed-back '{' dropped without this.
TEST(feed_stream_pushback_reader_both_halves) {
  const std::string s = "abc";
  StrReader r(s);
  PushbackReader<StrReader> pb(r);
  pb.unread('{');
  char b[4] = {0};
  CHECK_EQ(pb.readBytes(b, 3), (size_t)3);
  CHECK_EQ((const char*)b, "{ab");
  pb.unread('x');
  CHECK_EQ(pb.read(), 'x');
  CHECK_EQ(pb.read(), 'c');
  CHECK_EQ(pb.read(), -1);
  CHECK_EQ(pb.readBytes(b, 0), (size_t)0);
}

// R2-C4: a document that could not be allocated is FPE_NO_MEMORY before a
// byte is read -- rc1 reported it as element_too_big, a body fault.
TEST(feed_stream_unallocated_document_is_no_memory) {
  StaticJsonDocument<1024> filter;
  feedFillFilter(filter.to<JsonObject>());
  DynamicJsonDocument elem(0);
  const std::string js = feed(1);
  StrReader rd(js);
  int calls = 0;
  const FeedParseResult r = feedParseArray(rd, elem, filter, 8192, [&](JsonObject) { calls++; });
  CHECK_EQ((int)r.err, (int)FPE_NO_MEMORY);
  CHECK_EQ(rd.pos, (size_t)0);
  CHECK_EQ(calls, 0);
}
