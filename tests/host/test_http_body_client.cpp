// Host tests for net/http_body_client.h, the cloud fallback's body reader
// (rule 41): a scripted socket -> HttpBodyClient -> the production
// DeadlineStream -> StreamByteReader -> feedParseArray with real ArduinoJson.
// What they pin: a chunked feed parses whole in any segmentation; the byte
// cap and the deadlines count DECODED bytes; framing is never data; a fault
// or a short body is a failure, never a parse of garbage. Synthetic data.
#include <ArduinoJson.h>
#include <string>
#include <vector>
#include "minitest.h"
#include "core_shim.h"
#include "config.h"
#include "net/deadline_stream.h"
#include "net/feed_stream.h"
#include "net/http_body_client.h"

namespace {

// Bytes arrive in segments at scripted times; connected() lets host time
// pass (DeadlineStream's delay(2) is a no-op on the host).
struct Sock : Client {
  struct Seg { uint32_t atMs; std::string bytes; };
  std::vector<Seg> segs;
  std::string buf;
  size_t next = 0;
  bool closeAtEnd = true;
  size_t delivered = 0;
  bool stopped = false;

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
  void stop() override { stopped = true; }
  uint8_t connected() override {
    arrive();
    if (next >= segs.size()) return closeAtEnd ? 0 : (g_hostMs += 2, 1);
    g_hostMs += 2;
    return 1;
  }
};

void script(Sock& c, const std::string& s, size_t n, uint32_t t0, uint32_t stepMs) {
  for (size_t i = 0, k = 0; i < s.size(); i += n, k++)
    c.segs.push_back({t0 + (uint32_t)k * stepMs, s.substr(i, n)});
}

std::string plane(int i) {
  char b[160];
  snprintf(b, sizeof b,
           "{\"hex\":\"a%05x\",\"flight\":\"TST%04d\",\"lat\":0.%02d,\"lon\":10.%02d,"
           "\"seen_pos\":0.5,\"alt_baro\":12000}", i, i, i % 100, i % 100);
  return b;
}
std::string feed(int n) {
  std::string js = "{\"now\":1.0,\"ac\":[";
  for (int i = 0; i < n; i++) { if (i) js += ","; js += plane(i); }
  return js + "],\"total\":" + std::to_string(n) + "}";
}
// js in chunks of `size` bytes (the last may be shorter), with an extension
// on every other size line and a trailer.
std::string chunked(const std::string& js, size_t size) {
  std::string out;
  for (size_t i = 0, k = 0; i < js.size(); i += size, k++) {
    const std::string part = js.substr(i, size);
    char h[24];
    snprintf(h, sizeof h, k % 2 ? "%zx;n=%zu" : "%zX", part.size(), k);
    out += h;
    out += "\r\n" + part + "\r\n";
  }
  return out + "0\r\nX-T: 1\r\n\r\n";
}

HttpFramingPlan plan(HttpFraming m, uint32_t len = 0) { return {m, HFW_OK, len}; }

struct Run { FeedParseResult r; int cb; size_t decoded; BudgetStop stop; bool failed; };

Run parse(Sock& s, const HttpFramingPlan& p, uint32_t totalMs, uint32_t idleMs,
          size_t maxBytes, uint32_t limit = AR_FEED_BODY_MAX_BYTES) {
  StaticJsonDocument<1024> filter;
  feedFillFilter(filter.to<JsonObject>());
  DynamicJsonDocument elem(2048);
  HttpBodyClient body(s, p, limit);
  DeadlineStream ds(body, totalMs, idleMs, maxBytes);
  StreamByteReader in(ds);
  Run o = {};
  o.r = feedParseArray(in, elem, filter, 8192, [&](JsonObject) { o.cb++; });
  o.decoded = ds.consumed();
  o.stop = ds.stopReason();
  o.failed = body.failed();
  return o;
}

}  // namespace

// The whole cloud reply chunked, in every segment size from 1 byte up: all
// aircraft arrive and no framing byte reached the parser.
TEST(body_client_chunked_feed_in_any_segmentation) {
  const std::string js = feed(30);
  const std::string wire = chunked(js, 97);
  const size_t sizes[] = {1, 2, 3, 7, 64, 500, wire.size()};
  for (size_t seg : sizes) {
    g_hostMs = 1000;
    Sock s;
    script(s, wire, seg, 1000, 1);
    const Run o = parse(s, plan(HF_CHUNKED), 15000, 12000, AR_FEED_BODY_MAX_BYTES);
    CHECK_EQ(o.r.err, FPE_OK);
    CHECK_EQ(o.r.elements, 30);
    CHECK_EQ(o.cb, 30);
    CHECK_EQ(o.stop, BUDGET_OK);
    CHECK(!o.failed);
    CHECK(o.decoded <= js.size());       // data bytes only
  }
}

// Chunk boundaries that cut through tokens, strings and numbers.
TEST(body_client_chunk_boundaries_anywhere) {
  const std::string js = feed(3);
  for (size_t size = 1; size <= 40; size++) {
    g_hostMs = 1000;
    Sock s;
    script(s, chunked(js, size), 50, 1000, 1);
    const Run o = parse(s, plan(HF_CHUNKED), 15000, 12000, AR_FEED_BODY_MAX_BYTES);
    CHECK_EQ(o.r.err, FPE_OK);
    CHECK_EQ(o.cb, 3);
  }
}

// The byte cap counts decoded bytes. The wire is far larger than the data
// (one data byte per chunk), so a cap on the raw bytes would cut it short.
TEST(body_client_cap_counts_decoded_bytes) {
  const std::string js = feed(4);
  const std::string wire = chunked(js, 1);
  CHECK(wire.size() > 5 * js.size());
  g_hostMs = 1000;
  Sock s;
  script(s, wire, 4096, 1000, 1);
  const Run o = parse(s, plan(HF_CHUNKED), 15000, 12000, js.size());
  CHECK_EQ(o.r.err, FPE_OK);
  CHECK_EQ(o.cb, 4);
  // ...and it still bites: a cap below the data truncates the parse.
  g_hostMs = 1000;
  Sock t;
  script(t, wire, 4096, 1000, 1);
  const Run p = parse(t, plan(HF_CHUNKED), 15000, 12000, js.size() / 2);
  CHECK_EQ(p.r.err, FPE_TRUNCATED);
  CHECK_EQ(p.stop, BUDGET_BYTES);
  CHECK_EQ(p.decoded, js.size() / 2);
}

// A chunk declaring more than the limit fails at its size line: nothing of it
// is read, and the parse ends as a truncation, not a success.
TEST(body_client_oversized_chunk_fails_at_the_size_line) {
  g_hostMs = 1000;
  Sock s;
  script(s, "7\r\n{\"ac\":[\r\n" "7FFFFFFF\r\n" + std::string(4096, '{'), 512, 1000, 1);
  const Run o = parse(s, plan(HF_CHUNKED), 15000, 12000, AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK(o.failed);
  CHECK_EQ(o.decoded, (size_t)7);
  CHECK_EQ(s.delivered, (size_t)(3 + 7 + 2 + 6));   // up to the digit that overflowed the limit
}

// Every framing fault mid-body: the data before it is real, the parse is a
// truncation, and the client says it failed.
TEST(body_client_framing_faults_mid_body) {
  const std::string js = feed(5);
  const std::string good = chunked(js.substr(0, 120), 40);
  const std::string tails[] = {"zz\r\n", "5\r\nabcdeXY", "5 \r\nabcde\r\n", "5;\x01\r\n",
                               "5\nabcde\r\n", std::string(AR_HTTP_CHUNK_LINE_MAX + 8, '0')};
  for (const std::string& tail : tails) {
    g_hostMs = 1000;
    Sock s;
    std::string wire = good.substr(0, good.size() - strlen("0\r\nX-T: 1\r\n\r\n")) + tail;
    script(s, wire + js.substr(120), 33, 1000, 1);
    const Run o = parse(s, plan(HF_CHUNKED), 15000, 12000, AR_FEED_BODY_MAX_BYTES);
    CHECK(o.r.err != FPE_OK);
    CHECK(o.failed);
    CHECK(o.decoded <= 120 + 5);
  }
}

// The server closes inside a chunk, inside a size line, and before the last
// chunk's CRLF: each is a failure.
TEST(body_client_closed_mid_body_is_a_failure) {
  const std::string wire = chunked(feed(3), 50);
  const size_t cuts[] = {1, 4, 30, wire.size() / 2, wire.size() - 3};
  for (size_t cut : cuts) {
    g_hostMs = 1000;
    Sock s;
    script(s, wire.substr(0, cut), 16, 1000, 1);
    const Run o = parse(s, plan(HF_CHUNKED), 15000, 12000, AR_FEED_BODY_MAX_BYTES);
    if (cut < wire.size() - 20) CHECK(o.r.err != FPE_OK);
    CHECK(o.stop == BUDGET_OK);          // ended by the close, not a deadline
  }
  // Read to the end of the body by hand: a close before the final CRLF fails.
  g_hostMs = 1000;
  Sock s;
  script(s, "3\r\nabc\r\n0\r\n", 64, 1000, 1);
  HttpBodyClient b(s, plan(HF_CHUNKED), 100);
  uint8_t out[8];
  CHECK_EQ(b.read(out, sizeof out), 3);
  CHECK_EQ(b.available(), 0);
  CHECK_EQ((int)b.connected(), 0);
  CHECK(b.failed());
  CHECK_EQ(std::string(b.why()), std::string(chunkErrName(CHE_TRUNCATED)));
}

// Framing that drips is still bounded by the deadlines: they run on decoded
// bytes, so a server sending only extension bytes trips the idle stop.
TEST(body_client_dripped_framing_hits_the_deadline) {
  g_hostMs = 1000;
  Sock s;
  s.closeAtEnd = false;
  s.segs.push_back({1000, "7\r\n{\"ac\":[\r\n1;"});
  for (uint32_t k = 1; k < 200; k++) s.segs.push_back({1000 + k * 900, "a"});
  const Run o = parse(s, plan(HF_CHUNKED), 15000, 4000, AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK(o.stop == BUDGET_IDLE || o.stop == BUDGET_TOTAL);
  CHECK(g_hostMs < 1000 + 16000);
}

// Content-Length: exactly that many bytes, then end of input even though the
// socket stays open -- what follows is not body.
TEST(body_client_content_length_bounds_the_body) {
  const std::string js = feed(6);
  g_hostMs = 1000;
  Sock s;
  s.closeAtEnd = false;
  script(s, js + "{\"ac\":[" + plane(99) + "]}", 41, 1000, 1);
  HttpBodyClient b(s, plan(HF_LENGTH, (uint32_t)js.size()), AR_FEED_BODY_MAX_BYTES);
  std::string got;
  for (int guard = 0; guard < 100000 && b.connected(); guard++) {
    uint8_t buf[64];
    const int r = b.read(buf, sizeof buf);
    if (r > 0) got.append((const char*)buf, (size_t)r);
  }
  CHECK_EQ(got, js);
  CHECK_EQ(b.available(), 0);
  CHECK_EQ(b.read(), -1);
  CHECK(!b.failed());
  // Through the parser, the same body parses.
  g_hostMs = 1000;
  Sock t;
  script(t, js + "garbage", 41, 1000, 1);
  const Run o = parse(t, plan(HF_LENGTH, (uint32_t)js.size()), 15000, 12000,
                      AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(o.r.err, FPE_OK);
  CHECK_EQ(o.cb, 6);
}

// A Content-Length the server does not honour: shorter is a truncated
// parse, and a close before the length is a failure.
TEST(body_client_short_content_length) {
  const std::string js = feed(6);
  g_hostMs = 1000;
  Sock s;
  script(s, js, 41, 1000, 1);
  const Run o = parse(s, plan(HF_LENGTH, (uint32_t)js.size() / 2), 15000, 12000,
                      AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(o.r.err, FPE_TRUNCATED);
  CHECK(!o.failed);                      // the framing was honest; the JSON was cut
  g_hostMs = 1000;
  Sock t;
  script(t, js.substr(0, 100), 41, 1000, 1);
  const Run p = parse(t, plan(HF_LENGTH, (uint32_t)js.size()), 15000, 12000,
                      AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(p.r.err, FPE_TRUNCATED);
  CHECK(p.failed);
}

// No length, not chunked: the body is whatever comes before the close.
TEST(body_client_read_to_close) {
  g_hostMs = 1000;
  Sock s;
  script(s, feed(7), 29, 1000, 1);
  const Run o = parse(s, plan(HF_CLOSE), 15000, 12000, AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(o.r.err, FPE_OK);
  CHECK_EQ(o.cb, 7);
  CHECK(!o.failed);
}

// A refused framing reads nothing at all.
TEST(body_client_refused_reads_nothing) {
  g_hostMs = 1000;
  Sock s;
  script(s, feed(2), 4096, 1000, 1);
  const HttpFramingPlan p = {HF_REFUSE, HFW_CONTENT_CODING, 0};
  HttpBodyClient b(s, p, AR_FEED_BODY_MAX_BYTES);
  CHECK_EQ(b.available(), 0);
  CHECK_EQ(b.read(), -1);
  CHECK_EQ(b.peek(), -1);
  uint8_t buf[4];
  CHECK_EQ(b.read(buf, sizeof buf), 0);
  CHECK_EQ((int)b.connected(), 0);
  CHECK(!(bool)b);
  CHECK_EQ(s.delivered, (size_t)0);
  CHECK_EQ(std::string(b.why()), std::string("refused"));
}

// The rest of the Client interface: peek and read() see data only, writes
// and connects do nothing, stop() reaches the socket.
TEST(body_client_interface) {
  g_hostMs = 1000;
  Sock s;
  s.closeAtEnd = false;
  script(s, "2;e\r\nok\r\n0\r\n\r\n", 64, 1000, 1);
  HttpBodyClient b(s, plan(HF_CHUNKED), 100);
  CHECK((bool)b);
  CHECK_EQ(b.peek(), 'o');
  CHECK_EQ(b.read(), 'o');
  CHECK_EQ(b.available(), 1);
  CHECK_EQ(b.read(), 'k');
  CHECK_EQ(b.read(), -1);
  CHECK_EQ(b.available(), 0);
  CHECK_EQ((int)b.connected(), 0);      // the body ended
  CHECK(!b.failed());
  uint8_t z = 0;
  CHECK_EQ(b.write(z), (size_t)0);
  CHECK_EQ(b.write(&z, 1), (size_t)0);
  CHECK_EQ(b.connect("example.invalid", 443), 0);
  CHECK_EQ(b.connect(IPAddress(), 443), 0);
  b.flush();
  b.stop();
  CHECK(s.stopped);
  uint8_t buf[2];
  CHECK_EQ(b.read(buf, 0), 0);
}
