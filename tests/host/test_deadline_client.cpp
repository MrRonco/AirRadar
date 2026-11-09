// Host tests for net/deadline_client.h, the cloud request's header-phase
// deadline (security review of rule 41, M2). The client under test is the
// production template over a scripted socket; the reader is a copy of the
// reading skeleton of HTTPClient::handleHeaderResponse() and of
// Stream::timedRead()/readStringUntil() from the pinned core, so the test
// exercises exactly the loop a dripping peer holds open on the device.
// Synthetic data.
//
// PINNED: every copied loop below is from arduino-esp32 core 3.3.10
// (ci/pins.env). When the core moves, re-read HTTPClient::connect()
// (HTTPClient.cpp:1095-1121), handleHeaderResponse() (:1181-1294) and
// Stream::timedRead()/readStringUntil() (Stream.cpp:31-40, :239) against
// these copies before trusting a green run.
#include <string>
#include "minitest.h"
#include "core_shim.h"
#include "config.h"
#include "net/deadline_client.h"

namespace {

// A peer that sends `bytes`, byte i becoming readable at t0 + i * dripMs,
// and never closes. A read that finds nothing yet lets time pass to the next
// byte (at least 1 ms), as a poll of a real socket does. connect() takes
// connectMs (DNS, TCP and the TLS handshake) and the bytes start after it.
struct Drip : ESPLwIPClient {
  std::string bytes;
  uint32_t t0 = 0, dripMs = 0;
  size_t pos = 0;
  uint32_t connectMs = 0;
  int connectOk = 1;
  int connects = 0;

  using ESPLwIPClient::connect;
  int connect(const char*, uint16_t, int32_t) override {
    connects++;
    g_hostMs += connectMs;
    t0 = g_hostMs;
    return connectOk;
  }
  // Qualified: a virtual call would land in DeadlineClient's host overload
  // and hide whether its IP overload is hooked.
  int connect(IPAddress, uint16_t, int32_t) override { return Drip::connect("ip", 0, 0); }

  size_t due() const {
    if (dripMs == 0) return bytes.size();
    const size_t n = (size_t)((g_hostMs - t0) / dripMs) + 1;
    return n < bytes.size() ? n : bytes.size();
  }
  int available() override { return (int)(due() - pos); }
  int read(uint8_t* out, size_t n) override {
    const size_t have = due() - pos;
    if (have == 0) {                    // wait for the next byte, as a blocking poll would
      const uint32_t next = t0 + (uint32_t)(pos * dripMs);
      g_hostMs = (dripMs && pos < bytes.size() && (int32_t)(next - g_hostMs) > 0) ? next
                                                                                 : g_hostMs + 1;
      return -1;
    }
    if (n > have) n = have;
    memcpy(out, bytes.data() + pos, n);
    pos += n;
    return (int)n;
  }
  int read() override {
    uint8_t c;
    return read(&c, 1) == 1 ? (int)c : -1;
  }
  int peek() override { return due() > pos ? (unsigned char)bytes[pos] : -1; }
  using Client::write;
  size_t write(uint8_t) override { return 1; }
  uint8_t connected() override { return 1; }    // the peer never lets go
};

// Stream::timedRead() and readStringUntil(), Stream.cpp:31-40 and :239,
// with host time passing on each empty poll as real time does on the device.
int timedRead(Stream& s) {
  const uint32_t start = millis();
  do {
    const int c = s.read();
    if (c >= 0) return c;
    g_hostMs += 1;                      // a real poll takes time; without it a wait never ends
  } while (millis() - start < s.getTimeout());
  return -1;
}
std::string readStringUntil(Stream& s, char term) {
  std::string ret;
  int c = timedRead(s);
  while (c >= 0 && (char)c != term) {
    ret += (char)c;
    c = timedRead(s);
  }
  return ret;
}

const int kStillGoing = 1;    // the reader was still in the header loop at the horizon
const int kConnLost = -5;     // HTTPC_ERROR_CONNECTION_LOST
const int kReadTimeout = -11; // HTTPC_ERROR_READ_TIMEOUT

// HTTPClient::handleHeaderResponse()'s reading skeleton (HTTPClient.cpp:
// 1198-1294): HTTPClient::connected() is available() > 0 || connected()
// (:400), delay(10) is host time here. Stops at `horizonMs` of host time so
// the control case can show it would have gone on.
int headerLoop(Client& c, uint32_t tcpTimeoutMs, uint32_t horizonMs, size_t* longest) {
  const uint32_t start = g_hostMs;
  uint32_t last = g_hostMs;
  int code = 0;
  bool first = true;
  *longest = 0;
  while (c.available() > 0 || c.connected()) {
    if (g_hostMs - start > horizonMs) return kStillGoing;
    if (c.available() > 0) {
      std::string line = readStringUntil(c, '\n');
      if (!line.empty() && line.back() == '\r') line.pop_back();
      last = g_hostMs;
      if (line.size() > *longest) *longest = line.size();
      if (first) {
        first = false;
        code = atoi(line.c_str() + (line.find(' ') == std::string::npos ? 0 : line.find(' ') + 1));
      }
      if (line.empty()) return code;
    } else {
      if (g_hostMs - last > tcpTimeoutMs) return kReadTimeout;
      g_hostMs += 10;
    }
  }
  return kConnLost;
}

const uint32_t kTcpTimeout = 12000;   // tryCloud's HTTP_CLOUD_TIMEOUT_MS
const int kConnRefused = -1;          // HTTPC_ERROR_CONNECTION_REFUSED

// HTTPClient::connect() (HTTPClient.cpp:1095-1121) and then the header loop,
// as GET() runs them: connect(host, port, _connectTimeout), setTimeout(),
// connected(), then handleHeaderResponse().
int getHeaders(ESPLwIPClient& c, uint32_t horizonMs, size_t* longest) {
  if (!c.connect("cloud.test", 443, 5000)) return kConnRefused;
  c.setTimeout(kTcpTimeout);
  if (!(c.available() > 0 || c.connected())) return kConnRefused;
  return headerLoop(c, kTcpTimeout, horizonMs, longest);
}

// One header line every ~5 s, each byte 100 ms apart: never idle for 12 s,
// so HTTPClient's own timeout never fires.
std::string drippedHeaders() {
  std::string s = "HTTP/1.1 200 OK\r\n";
  for (int i = 0; i < 2000; i++) s += "X-Pad: " + std::string(40, 'a') + "\r\n";
  return s;
}

}  // namespace

TEST(deadline_client_a_prompt_response_reads_as_normal) {
  g_hostMs = 1000;
  DeadlineClient<Drip> c;
  c.bytes = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
  c.t0 = g_hostMs;
  c.dripMs = 1;
  c.armDeadline(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  c.setTimeout(kTcpTimeout);                    // HTTPClient::connect() does this
  size_t longest = 0;
  CHECK_EQ(headerLoop(c, kTcpTimeout, 60000, &longest), 200);
  CHECK(!c.deadlinePassed());
  CHECK_EQ(c.getTimeout(), (unsigned long)kTcpTimeout);
  c.disarmDeadline();
  // The body is the body budget's business: the header deadline is gone.
  g_hostMs += AR_CLOUD_HEAD_MS * 3;
  uint8_t buf[16];
  CHECK_EQ(c.read(buf, sizeof buf), 5);
  CHECK(memcmp(buf, "hello", 5) == 0);
  CHECK(c.connected());
}

// The control: without the deadline the peer holds the loop for as long as
// it likes (an hour here, and still going).
TEST(deadline_client_control_a_dripping_peer_holds_a_plain_client) {
  g_hostMs = 1000;
  Drip c;
  c.bytes = drippedHeaders();
  c.t0 = g_hostMs;
  c.dripMs = 100;
  c.setTimeout(kTcpTimeout);
  size_t longest = 0;
  CHECK_EQ(headerLoop(c, kTcpTimeout, 3600000, &longest), kStillGoing);
}

TEST(deadline_client_a_dripping_peer_is_cut_at_the_deadline) {
  g_hostMs = 1000;
  const uint32_t t0 = g_hostMs;
  DeadlineClient<Drip> c;
  c.bytes = drippedHeaders();
  c.t0 = g_hostMs;
  c.dripMs = 100;
  c.armDeadline(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  c.setTimeout(kTcpTimeout);
  size_t longest = 0;
  CHECK_EQ(headerLoop(c, kTcpTimeout, 3600000, &longest), kConnLost);
  CHECK(c.deadlinePassed());
  CHECK(g_hostMs - t0 >= AR_CLOUD_HEAD_MS);
  CHECK(g_hostMs - t0 <= AR_CLOUD_HEAD_MS + 200);   // a byte and a poll late at most
}

// One line that never ends, a byte every 100 ms: the readStringUntil() that
// is already waiting when the deadline passes must return, not run on.
TEST(deadline_client_cuts_a_line_already_being_read) {
  g_hostMs = 1000;
  const uint32_t t0 = g_hostMs;
  DeadlineClient<Drip> c;
  c.bytes = "HTTP/1.1 200 OK\r\nX-Long: " + std::string(100000, 'b');
  c.t0 = g_hostMs;
  c.dripMs = 100;
  c.armDeadline(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  c.setTimeout(kTcpTimeout);
  size_t longest = 0;
  CHECK_EQ(headerLoop(c, kTcpTimeout, 3600000, &longest), kConnLost);
  CHECK(g_hostMs - t0 <= AR_CLOUD_HEAD_MS + 200);
  CHECK(longest <= AR_CLOUD_HEAD_MS / 100 + 1);
}

// A fast peer that never sends '\n': the deadline is far off, but the line
// would grow without bound. The byte cap stops it.
TEST(deadline_client_caps_the_header_bytes) {
  g_hostMs = 1000;
  DeadlineClient<Drip> c;
  c.bytes = "HTTP/1.1 200 OK\r\nX-Flood: " + std::string(200000, 'c');
  c.t0 = g_hostMs;
  c.dripMs = 0;                                   // all of it at once
  c.armDeadline(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  c.setTimeout(kTcpTimeout);
  size_t longest = 0;
  CHECK_EQ(headerLoop(c, kTcpTimeout, 3600000, &longest), kConnLost);
  CHECK(c.deadlinePassed());
  CHECK_EQ(c.pos, (size_t)AR_CLOUD_HEAD_MAX_BYTES);  // not one byte more off the socket
  CHECK(longest <= AR_CLOUD_HEAD_MAX_BYTES);
  CHECK(g_hostMs - 1000 < 1000);                  // and promptly
}

// Past the deadline every read fails, whichever entry point HTTPClient uses,
// and the stream timeout goes back to 0 however often it is set.
TEST(deadline_client_every_read_fails_once_passed) {
  g_hostMs = 5000;
  DeadlineClient<Drip> c;
  c.bytes = std::string(64, 'd');
  c.t0 = 0;
  c.dripMs = 0;
  c.armDeadline(1000, 4096);
  uint8_t b[8];
  CHECK_EQ(c.read(b, 4), 4);                      // inside the limit: data
  CHECK_EQ(c.read(), (int)'d');
  CHECK_EQ(c.peek(), (int)'d');
  CHECK(c.available() > 0);
  CHECK(c.connected());
  g_hostMs = 6000;
  CHECK_EQ(c.available(), 0);
  CHECK_EQ(c.read(), -1);
  CHECK_EQ(c.read(b, sizeof b), -1);
  CHECK_EQ(c.peek(), -1);
  CHECK(!c.connected());
  CHECK(c.deadlinePassed());
  CHECK_EQ(c.getTimeout(), 0ul);
  c.setTimeout(kTcpTimeout);                      // HTTPClient::connect() after a slow handshake
  CHECK_EQ(c.available(), 0);
  CHECK_EQ(c.getTimeout(), 0ul);
  CHECK_EQ(c.pos, (size_t)5);                     // nothing read past the deadline
  // Never armed: a plain client.
  DeadlineClient<Drip> p;
  p.bytes = "xy";
  CHECK_EQ(p.read(), (int)'x');
  CHECK(!p.deadlinePassed());
}

// HTTPClient reads its headers a byte at a time, but a bulk read must not
// carry the count past the cap either: it is clamped to what is left.
TEST(deadline_client_a_bulk_read_stops_at_the_cap) {
  g_hostMs = 1000;
  DeadlineClient<Drip> c;
  c.bytes = std::string(64, 'e');
  c.armDeadline(AR_CLOUD_HEAD_MS, 10);
  uint8_t b[64];
  CHECK_EQ(c.read(b, 4), 4);
  CHECK_EQ(c.read(b, sizeof b), 6);
  CHECK_EQ(c.pos, (size_t)10);
  CHECK_EQ(c.read(b, sizeof b), -1);
  CHECK(c.deadlinePassed());
}

// Code re-check 1. The deadline starts when the connection is up: a 15 s
// connect and handshake (HTTPClient's 5 s TCP bound plus the 10 s TLS
// bound) still leaves the response all of AR_CLOUD_HEAD_MS. Armed at the
// GET, this 8 s response would have been cut at 5 s.
TEST(deadline_client_starts_the_deadline_at_the_connection) {
  g_hostMs = 1000;
  DeadlineClient<Drip> c;
  c.bytes = drippedHeaders().substr(0, 17) + std::string(70, 'h') + "\r\n\r\n";
  c.dripMs = 8000 / 91;                           // the whole response over ~8 s
  c.connectMs = 15000;
  c.armDeadlineOnConnect(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  CHECK(!c.deadlinePassed());
  size_t longest = 0;
  CHECK_EQ(getHeaders(c, 3600000, &longest), 200);
  CHECK_EQ(c.connects, 1);
  CHECK(!c.deadlinePassed());
  CHECK(g_hostMs - 1000 > 15000 + 7000);          // it really took that long
}

TEST(deadline_client_cuts_a_dripping_peer_a_full_budget_after_the_connection) {
  g_hostMs = 1000;
  DeadlineClient<Drip> c;
  c.bytes = drippedHeaders();
  c.dripMs = 100;
  c.connectMs = 15000;
  c.armDeadlineOnConnect(AR_CLOUD_HEAD_MS, AR_CLOUD_HEAD_MAX_BYTES);
  size_t longest = 0;
  CHECK_EQ(getHeaders(c, 3600000, &longest), kConnLost);
  CHECK(c.deadlinePassed());
  CHECK(g_hostMs >= 1000 + 15000 + AR_CLOUD_HEAD_MS);
  CHECK(g_hostMs <= 1000 + 15000 + AR_CLOUD_HEAD_MS + 200);
}

// A connection that never came up arms nothing, and a disarm clears what
// was pending: the next connection on the same object is not cut.
TEST(deadline_client_no_connection_no_deadline) {
  g_hostMs = 1000;
  DeadlineClient<Drip> c;
  c.bytes = "xyz";
  c.connectOk = 0;
  c.armDeadlineOnConnect(1, AR_CLOUD_HEAD_MAX_BYTES);
  size_t longest = 0;
  CHECK_EQ(getHeaders(c, 60000, &longest), kConnRefused);
  g_hostMs += 100000;
  CHECK_EQ(c.available(), 3);                     // reads are not cut
  CHECK(!c.deadlinePassed());
  c.disarmDeadline();
  c.connectOk = 1;
  CHECK(c.connect("cloud.test", 443, 5000));
  g_hostMs += 100000;
  CHECK(!c.deadlinePassed());
  CHECK_EQ(c.read(), (int)'x');
  // The IP overload arms as well (HTTPClient uses the host one).
  DeadlineClient<Drip> d;
  d.bytes = "q";
  d.armDeadlineOnConnect(0, AR_CLOUD_HEAD_MAX_BYTES);
  CHECK(!d.deadlinePassed());
  IPAddress ip;
  CHECK_EQ(d.connect(ip, 443, 5000), 1);
  CHECK_EQ(d.available(), 0);                     // a 0 ms budget: passed at the connection
  CHECK(d.deadlinePassed());
}
