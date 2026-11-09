// Host tests for the PRODUCTION feed reader chain (R3-C5): a scripted Client
// -> net/deadline_stream.h's DeadlineStream -> StreamByteReader ->
// net/feed_stream.h's feedParseArray with real ArduinoJson. test_feed_stream_
// json.cpp drives the parser through a string reader that only mirrors this
// interface; here the bytes go through the classes the device runs.
// Synthetic data only.
#include <ArduinoJson.h>
#include <string>
#include <vector>
#include "minitest.h"
#include "core_shim.h"
#include "net/deadline_stream.h"
#include "net/feed_stream.h"

namespace {

// Bytes arrive in segments at scripted times. DeadlineStream waits with
// delay(2), which the desktop shim makes a no-op, so connected() is where
// this client lets host time pass while nothing has arrived.
struct ScriptClient : Client {
  struct Seg { uint32_t atMs; std::string bytes; };
  std::vector<Seg> segs;
  std::string buf;          // arrived, unread
  size_t next = 0;
  bool closeAtEnd = true;   // the server closes after the last segment
  size_t delivered = 0;     // bytes handed to the reader

  void arrive() {
    while (next < segs.size() && segs[next].atMs <= g_hostMs) buf += segs[next++].bytes;
  }
  int available() override { arrive(); return (int)buf.size(); }
  int read() override {
    arrive();
    if (buf.empty()) return -1;
    const unsigned char c = (unsigned char)buf[0];
    buf.erase(0, 1);
    delivered++;
    return c;
  }
  int read(uint8_t* out, size_t n) override {
    arrive();
    if (buf.empty()) return -1;
    if (n > buf.size()) n = buf.size();
    memcpy(out, buf.data(), n);
    buf.erase(0, n);
    delivered += n;
    return (int)n;
  }
  int peek() override { arrive(); return buf.empty() ? -1 : (unsigned char)buf[0]; }
  using Client::write;
  size_t write(uint8_t) override { return 0; }
  uint8_t connected() override {
    arrive();
    if (next >= segs.size()) return closeAtEnd ? 0 : (g_hostMs += 2, 1);
    g_hostMs += 2;          // the stream's delay(2)
    return 1;
  }
  size_t unread() { arrive(); return buf.size() + [&] {
      size_t r = 0; for (size_t i = next; i < segs.size(); i++) r += segs[i].bytes.size(); return r;
    }(); }
};

std::string plane(int i) {
  char b[160];
  snprintf(b, sizeof b,
           "{\"hex\":\"a%05x\",\"flight\":\"TST%04d\",\"lat\":0.%02d,\"lon\":10.%02d,"
           "\"seen_pos\":0.5,\"alt_baro\":12000}", i, i, i % 100, i % 100);
  return b;
}

std::string body(int n) {
  std::string js = "{\"now\":1.0,\"aircraft\":[";
  for (int i = 0; i < n; i++) { if (i) js += ","; js += plane(i); }
  return js + "]}\n";
}

struct Run { FeedParseResult r; int cb; size_t consumed, streamConsumed; BudgetStop stop; };

Run parse(ScriptClient& c, uint32_t totalMs, uint32_t idleMs, size_t maxBytes) {
  StaticJsonDocument<1024> filter;
  feedFillFilter(filter.to<JsonObject>());
  DynamicJsonDocument elem(2048);
  DeadlineStream ds(c, totalMs, idleMs, maxBytes);
  StreamByteReader in(ds);
  Run o = {};
  o.r = feedParseArray(in, elem, filter, 8192, [&](JsonObject) { o.cb++; });
  o.consumed = in.consumed();
  o.streamConsumed = ds.consumed();
  o.stop = ds.stopReason();
  return o;
}

// Split a string into n-byte segments arriving stepMs apart from t0.
void script(ScriptClient& c, const std::string& s, size_t n, uint32_t t0, uint32_t stepMs) {
  for (size_t i = 0, k = 0; i < s.size(); i += n, k++)
    c.segs.push_back({t0 + (uint32_t)k * stepMs, s.substr(i, n)});
}

}  // namespace

// A whole feed in awkward segment sizes: every element arrives, the reader's
// count equals the stream's, and nothing past the array was taken -- the
// rest of the body stays on the socket for drainLocal (keep-alive).
TEST(deadline_reader_whole_feed_in_odd_segments) {
  g_hostMs = 1000;
  ScriptClient c;
  const std::string js = body(25);
  script(c, js, 37, 1000, 3);
  const Run o = parse(c, 8000, 4000, 1 << 20);
  CHECK_EQ(o.r.err, FPE_OK);
  CHECK_EQ(o.r.elements, 25);
  CHECK_EQ(o.cb, 25);
  CHECK_EQ(o.stop, BUDGET_OK);
  CHECK_EQ(o.consumed, o.streamConsumed);
  CHECK_EQ(o.consumed, c.delivered);
  CHECK_EQ(o.consumed + c.unread(), js.size());
  CHECK(c.unread() <= 3);                  // at most "}\n" after the ']'
}

// A drip feed: one segment every 3 s. The total budget stops it; the parse
// reports a truncation, never success, and the stop reason names the budget.
TEST(deadline_reader_drip_feed_stops_at_the_total_budget) {
  g_hostMs = 5000;
  ScriptClient c;
  script(c, body(10), 8, 5000, 3000);
  const uint32_t t0 = g_hostMs;
  const Run o = parse(c, 8000, 4000, 1 << 20);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK_EQ(o.stop, BUDGET_TOTAL);
  CHECK(g_hostMs - t0 <= 8000 + 4);
}

// Silence after a start: the idle budget, not the total, ends it.
TEST(deadline_reader_silence_stops_at_the_idle_budget) {
  g_hostMs = 100;
  ScriptClient c;
  const std::string js = body(4);
  c.segs.push_back({100, js.substr(0, 60)});
  c.segs.push_back({60000, js.substr(60)});
  const Run o = parse(c, 15000, 2000, 1 << 20);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK_EQ(o.stop, BUDGET_IDLE);
}

// The server closes mid-array: EOF is a truncation, with no budget stop.
TEST(deadline_reader_close_mid_array_is_truncated) {
  g_hostMs = 0;
  ScriptClient c;
  const std::string js = body(6);
  script(c, js.substr(0, js.size() / 2), 50, 0, 1);
  const Run o = parse(c, 8000, 4000, 1 << 20);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK_EQ(o.stop, BUDGET_OK);
  CHECK(o.r.elements < 6);
}

// The byte cap ends an endless body however fast it arrives.
TEST(deadline_reader_byte_cap_ends_a_long_body) {
  g_hostMs = 0;
  ScriptClient c;
  c.closeAtEnd = false;
  script(c, body(200), 512, 0, 0);
  const Run o = parse(c, 60000, 60000, 4096);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK_EQ(o.stop, BUDGET_BYTES);
  CHECK(o.consumed <= 4096);
}

// The single-byte face the HTTP and route paths use: read(), peek() and
// available() honour the same budget as readBytes(), and StreamByteReader's
// bulk read counts what it took.
TEST(deadline_stream_single_byte_interface_and_bulk_reader) {
  g_hostMs = 0;
  ScriptClient c;
  c.segs.push_back({0, "abcdef"});
  DeadlineStream ds(c, 1000, 500, 4);
  CHECK_EQ(ds.available(), 6);
  CHECK_EQ(ds.peek(), 'a');
  CHECK_EQ(ds.read(), 'a');
  StreamByteReader in(ds);
  char b[8] = {0};
  CHECK_EQ(in.readBytes(b, 2), (size_t)2);
  CHECK(b[0] == 'b' && b[1] == 'c');
  CHECK_EQ(in.consumed(), (size_t)2);
  CHECK_EQ(ds.read(), 'd');               // 4 bytes: the cap is reached
  CHECK_EQ(ds.read(), -1);
  CHECK_EQ(ds.stopReason(), BUDGET_BYTES);
  CHECK_EQ(ds.available(), 0);            // stopped: nothing more is offered
  CHECK_EQ(ds.peek(), -1);
  CHECK_EQ(ds.consumed(), (size_t)4);
  CHECK_EQ(ds.write((uint8_t)'x'), (size_t)0);   // read-only
  ds.flush();
}

// EOF on the single-byte path: the server closed with nothing buffered.
TEST(deadline_stream_read_at_eof) {
  g_hostMs = 0;
  ScriptClient c;
  c.segs.push_back({0, "z"});
  DeadlineStream ds(c, 1000, 500, 0);
  CHECK_EQ(ds.read(), 'z');
  CHECK_EQ(ds.read(), -1);
  CHECK_EQ(ds.stopReason(), BUDGET_OK);
}
