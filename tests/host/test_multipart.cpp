// Host tests for logic/multipart: the /update body reader that replaces the
// stock _parseForm (reviews R3-S1, R3-S7). The reviewer's host reproduction
// (scratch/sec-r3/parse: private working notes, not published) drove the
// core's own _parseForm with four bodies:
// an empty one took 4 timed-out 5 s reads, and two malformed ones never
// returned at all. Here the same bodies must end -- as an error, within the
// deadlines -- and a well-formed upload must arrive byte for byte however
// the network splits it.
#include "minitest.h"
#include "logic/multipart.h"
#include <string.h>
#include <string>
#include <vector>

namespace {
struct Rec {
  std::vector<std::string> events;
  std::string data;
  bool refuseField = true;      // what /update does with a non-file part
  int refuseStartNo = 0;        // refuse the Nth partStart (1-based), 0 = never
  size_t stopAfterBytes = 0;    // data() says stop once this many arrived, 0 = never
  int starts = 0;
};
bool rStart(void* c, bool isFile) {
  Rec* r = (Rec*)c;
  r->starts++;
  r->events.push_back(isFile ? "file" : "field");
  if (r->refuseStartNo && r->starts == r->refuseStartNo) return false;
  return isFile || !r->refuseField;
}
bool rData(void* c, const uint8_t* p, size_t n) {
  Rec* r = (Rec*)c;
  r->data.append((const char*)p, n);
  return !(r->stopAfterBytes && r->data.size() >= r->stopAfterBytes);
}
void rEnd(void* c) { ((Rec*)c)->events.push_back("end"); }
MpSink sinkFor(Rec& r) { return MpSink{&r, rStart, rData, rEnd}; }

const char* kB = "----airradarB0undary";
std::string filePart(const std::string& payload, const char* b = kB) {
  return std::string("--") + b + "\r\nContent-Disposition: form-data; name=\"fw\"; "
         "filename=\"airradar-ota.bin\"\r\nContent-Type: application/octet-stream\r\n\r\n" +
         payload + "\r\n--" + b + "--\r\n";
}
// Every byte value, plus the lookalikes a naive delimiter search trips on.
std::string nastyPayload() {
  std::string p;
  for (int i = 0; i < 256; i++) p += (char)i;
  p += "\r\n--";
  p += "\r\n--" + std::string(kB).substr(0, 10);
  p += "\r\r\n--" + std::string(kB) + "x";        // not the delimiter: no CRLF before?
  p += "\r\n-";
  p += "\r";
  for (int i = 0; i < 3000; i++) p += (char)(i * 31);
  return p;
}
MpStatus scanIn(MpScan& s, const std::string& body, size_t chunk, Rec& r) {
  MpStatus st = MP_MORE;
  for (size_t i = 0; i < body.size() && (st == MP_MORE || st == MP_DONE); i += chunk) {
    const size_t n = body.size() - i < chunk ? body.size() - i : chunk;
    st = mpFeed(&s, (const uint8_t*)body.data() + i, n, sinkFor(r));
  }
  if (st == MP_MORE || st == MP_DONE) st = mpEnd(&s);
  return st;
}
}  // namespace

TEST(mp_a_file_part_arrives_intact_at_any_split) {
  // The payload must not contain the real delimiter, so drop the one test
  // string above that contains "\r\n--<boundary>" verbatim after a CR.
  std::string payload = nastyPayload();
  const std::string real = std::string("\r\n--") + kB;
  for (size_t at; (at = payload.find(real)) != std::string::npos;) payload.erase(at, 2);
  const std::string body = filePart(payload);
  for (size_t chunk : {(size_t)1, (size_t)2, (size_t)3, (size_t)7, (size_t)64, (size_t)1436,
                       body.size()}) {
    MpScan s;
    CHECK(mpInit(&s, kB, strlen(kB)));
    Rec r;
    CHECK_EQ(scanIn(s, body, chunk, r), MP_DONE);
    CHECK(r.data == payload);
    CHECK_EQ(r.events.size(), (size_t)2);
    CHECK(r.events[0] == "file");
    CHECK(r.events[1] == "end");
  }
}

// The reviewer's four bodies, boundary B. None may hang; the first three are
// errors, and the fourth is well formed but a field, which /update refuses.
TEST(mp_the_reviewers_bodies_all_end) {
  struct { const char* body; MpStatus want; } cases[] = {
      {"", MP_ERROR},
      {"--B\r\nX\r\n", MP_ERROR},
      {"--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n", MP_STOPPED},
      {"--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n--B--\r\n", MP_STOPPED},
  };
  for (auto& c : cases) {
    MpScan s;
    CHECK(mpInit(&s, "B", 1));
    Rec r;
    CHECK_EQ(scanIn(s, c.body, 1, r), c.want);
  }
  // And a field part with the field allowed, but the body cut before the close:
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  r.refuseField = false;
  CHECK_EQ(scanIn(s, "--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n", 1, r),
           MP_ERROR);
  CHECK(s.err != nullptr);
}

TEST(mp_structure_is_strict) {
  const char* bad[] = {
      "preamble\r\n--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"x\"\r\n\r\nv\r\n--B--",
      "--B--\r\n",                                                      // no part at all
      "--BX\r\nContent-Disposition: form-data; name=\"f\"; filename=\"x\"\r\n\r\nv\r\n--B--",
      "--B\r\nContent-Type: text/plain\r\n\r\nv\r\n--B--",            // no disposition
      "--B\r\nno colon here\r\n\r\nv\r\n--B--",
      "--B\r\nContent-Disposition: attachment; filename=\"x\"\r\n\r\nv\r\n--B--",  // not form-data
      "--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"x\"\r\n\r\nv\r\n--Bzz",
      "--B\rX",
  };
  for (const char* b : bad) {
    MpScan s;
    CHECK(mpInit(&s, "B", 1));
    Rec r;
    r.refuseField = false;
    CHECK_EQ(scanIn(s, b, 1, r), MP_ERROR);
    CHECK(s.err != nullptr);
  }
  // Header lines are capped in length and number.
  std::string longLine = "--B\r\nContent-Disposition: form-data; name=\"" +
                         std::string(MP_LINE_MAX, 'n') + "\"\r\n\r\nv\r\n--B--";
  std::string many = "--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"x\"\r\n";
  for (int i = 0; i < MP_HEADER_LINES; i++) many += "X-A: 1\r\n";
  many += "\r\nv\r\n--B--";
  for (const std::string& b : {longLine, many}) {
    MpScan s;
    CHECK(mpInit(&s, "B", 1));
    Rec r;
    CHECK_EQ(scanIn(s, b, 5, r), MP_ERROR);
  }
}

// A second file part reaches the sink, which (ota_upload, R2-S1) refuses it.
TEST(mp_a_second_part_is_offered_and_can_be_refused) {
  const std::string body =
      std::string("--B\r\nContent-Disposition: form-data; name=\"a\"; filename=\"1\"\r\n\r\none") +
      "\r\n--B\r\nContent-Disposition: form-data; name=\"b\"; filename=\"2\"\r\n\r\ntwo\r\n--B--\r\n";
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  r.refuseStartNo = 2;
  CHECK_EQ(scanIn(s, body, 3, r), MP_STOPPED);
  CHECK(r.data == "one");
  MpScan s2;
  CHECK(mpInit(&s2, "B", 1));
  Rec r2;
  CHECK_EQ(scanIn(s2, body, 3, r2), MP_DONE);
  CHECK(r2.data == "onetwo");
  CHECK_EQ(r2.starts, 2);
}

TEST(mp_epilogue_ignored_and_data_refusal_stops) {
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  CHECK_EQ(scanIn(s, filePart("abc", "B") + "trailing epilogue", 4, r), MP_DONE);
  CHECK(r.data == "abc");
  MpScan s2;
  CHECK(mpInit(&s2, "B", 1));
  Rec r2;
  r2.stopAfterBytes = 2;
  CHECK_EQ(scanIn(s2, filePart(std::string(5000, 'z'), "B"), 100, r2), MP_STOPPED);
}

TEST(mp_boundary_rules) {
  MpScan s;
  CHECK(!mpInit(&s, "", 0));
  const std::string b70(MP_BOUNDARY_MAX, 'a'), b71(MP_BOUNDARY_MAX + 1, 'a');
  CHECK(mpInit(&s, b70.c_str(), b70.size()));
  CHECK(!mpInit(&s, b71.c_str(), b71.size()));
  CHECK(!mpInit(&s, "a\rb", 3));
  CHECK(!mpInit(&s, "a\nb", 3));
  CHECK(!mpInit(&s, "a\"b", 3));
  CHECK(!mpInit(&s, "ab ", 3));                    // may not end in a space
  CHECK(mpInit(&s, "----WebKitFormBoundaryAbC09'()+_,-./:=?", 39));

  size_t off = 0, len = 0;
  const char* v = "multipart/form-data; boundary=----WebKitFormBoundaryx7";
  CHECK(mpBoundaryOf(v, strlen(v), &off, &len));
  CHECK(std::string(v + off, len) == "----WebKitFormBoundaryx7");
  v = "Multipart/Form-Data;BOUNDARY=\"quoted b\"";
  CHECK(mpBoundaryOf(v, strlen(v), &off, &len));
  CHECK(std::string(v + off, len) == "quoted b");
  v = "multipart/form-data; charset=utf-8; boundary=zz";
  CHECK(mpBoundaryOf(v, strlen(v), &off, &len));
  CHECK(std::string(v + off, len) == "zz");
  const char* no[] = {"multipart/mixed; boundary=zz", "multipart/form-data",
                      "multipart/form-data; boundary=", "multipart/form-data; boundary=\"zz",
                      "text/plain; boundary=zz", "multipart/form-datax; boundary=zz"};
  for (const char* n : no) CHECK(!mpBoundaryOf(n, strlen(n), &off, &len));
}

// --- the driver: deadlines and Content-Length ---------------------------------
namespace {
struct FakeConn {
  std::string body;
  size_t pos = 0;
  size_t perRecv = 1436;
  uint32_t clock = 0;
  uint32_t gapAfter = 0;      // after this many bytes, stop sending (0 = never)
  uint32_t msPerByte = 0;     // trickle: one byte per this many ms, 0 = instant
  uint32_t nextAt = 0;
  bool closeAtEnd = false;
};
int fcRecv(void* c, uint8_t* buf, size_t cap) {
  FakeConn* f = (FakeConn*)c;
  if (f->gapAfter && f->pos >= f->gapAfter) return 0;
  if (f->pos >= f->body.size()) return f->closeAtEnd ? -1 : 0;
  if (f->msPerByte) {
    if (f->clock < f->nextAt) return 0;
    f->nextAt = f->clock + f->msPerByte;
    buf[0] = (uint8_t)f->body[f->pos++];
    return 1;
  }
  size_t n = f->body.size() - f->pos;
  if (n > cap) n = cap;
  if (n > f->perRecv) n = f->perRecv;
  memcpy(buf, f->body.data() + f->pos, n);
  f->pos += n;
  return (int)n;
}
void fcWait(void* c, uint32_t ms) { ((FakeConn*)c)->clock += ms; }
uint32_t fcNow(void* c) { return ((FakeConn*)c)->clock; }
MpRecvOps opsFor(FakeConn& f) { return MpRecvOps{&f, fcRecv, fcWait, fcNow}; }
const MpDriveLimits kDl = {120000, 5000, 50};
}  // namespace

TEST(mpd_a_complete_upload_is_ok) {
  FakeConn f;
  f.body = filePart(std::string(200000, 'q'));
  MpScan s;
  CHECK(mpInit(&s, kB, strlen(kB)));
  Rec r;
  uint8_t buf[1436];
  CHECK_EQ(mpDrive(&s, sinkFor(r), opsFor(f), f.body.size(), kDl, buf, sizeof(buf)), MPD_OK);
  CHECK_EQ(r.data.size(), (size_t)200000);
}

// The reviewer's never-returning case, as a live socket: a correct boundary
// line, a junk line, then silence. The core waited 5 s per read for ever.
TEST(mpd_a_stalled_malformed_body_ends_at_the_idle_deadline) {
  FakeConn f;
  f.body = "--B\r\nX\r\n";
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  uint8_t buf[64];
  // Content-Length promises more than is sent, so the reader must wait -- and stop.
  CHECK_EQ(mpDrive(&s, sinkFor(r), opsFor(f), 4096, kDl, buf, sizeof(buf)), MPD_MALFORMED);
  // Junk is caught as soon as it is read; silence after a valid start is idle:
  FakeConn g;
  g.body = "--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"x\"\r\n\r\nabc";
  MpScan s2;
  CHECK(mpInit(&s2, "B", 1));
  Rec r2;
  CHECK_EQ(mpDrive(&s2, sinkFor(r2), opsFor(g), 100000, kDl, buf, sizeof(buf)), MPD_IDLE);
  CHECK(g.clock >= kDl.idleMs);
  CHECK(g.clock <= kDl.idleMs + kDl.sliceMs);
}

TEST(mpd_a_trickle_ends_at_the_total_deadline) {
  FakeConn f;
  f.body = filePart(std::string(100000, 't'), "B");
  f.msPerByte = 1000;                              // inside the idle limit every time
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  uint8_t buf[64];
  CHECK_EQ(mpDrive(&s, sinkFor(r), opsFor(f), f.body.size(), kDl, buf, sizeof(buf)), MPD_TOTAL);
  CHECK(f.clock <= kDl.totalMs + kDl.sliceMs + 1000);
}

TEST(mpd_content_length_bounds_the_read) {
  // Never reads past Content-Length (the next bytes are not ours), and a
  // body that ends before the close is malformed, not waited on.
  FakeConn f;
  const std::string whole = filePart("xyz", "B");
  f.body = whole + "GET / HTTP/1.1\r\n\r\n";
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  uint8_t buf[8];
  CHECK_EQ(mpDrive(&s, sinkFor(r), opsFor(f), whole.size(), kDl, buf, sizeof(buf)), MPD_OK);
  CHECK_EQ(f.pos, whole.size());
  FakeConn g;
  g.body = whole;
  MpScan s2;
  CHECK(mpInit(&s2, "B", 1));
  Rec r2;
  CHECK_EQ(mpDrive(&s2, sinkFor(r2), opsFor(g), whole.size() - 6, kDl, buf, sizeof(buf)),
           MPD_MALFORMED);
  CHECK_EQ(g.clock, 0u);                           // decided at once, no waiting
}

TEST(mpd_close_and_refusal) {
  FakeConn f;
  f.body = "--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"x\"\r\n\r\nab";
  f.closeAtEnd = true;
  MpScan s;
  CHECK(mpInit(&s, "B", 1));
  Rec r;
  uint8_t buf[64];
  CHECK_EQ(mpDrive(&s, sinkFor(r), opsFor(f), 1000, kDl, buf, sizeof(buf)), MPD_CLOSED);
  FakeConn g;
  g.body = "--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n--B--\r\n";
  MpScan s2;
  CHECK(mpInit(&s2, "B", 1));
  Rec r2;
  CHECK_EQ(mpDrive(&s2, sinkFor(r2), opsFor(g), g.body.size(), kDl, buf, sizeof(buf)),
           MPD_STOPPED);
  CHECK(strlen(mpDriveResultName(MPD_IDLE)) > 0);
  CHECK(strcmp(mpDriveResultName(MPD_OK), mpDriveResultName(MPD_TOTAL)) != 0);
}

// R4-C1 / mutant N9 ("s->m = 0" in place of the CR restart). On a delimiter
// mismatch the mismatching byte itself may begin the real delimiter -- and
// only a CR can, since the delimiter holds one CR, at its start. Data that
// ENDS in CR right before the delimiter is the case: without the restart the
// closing boundary is swallowed as data and a good upload is refused. The
// mixed-payload test above never put a CR in that position. Look-alike tails
// after the reviewer's scratch/code-r4/sim/r4_mp.cpp (private working notes,
// not published), at four splits.
TEST(mp_a_cr_just_before_the_delimiter_restarts_the_match) {
  const char* b = "XyZ9";
  const char* tails[] = {"",        "\r",          "\r\r",          "\r\n",
                         "\r\n-",   "\r\n--",      "\r\n--Xy",      "\r\n--XyZ",
                         "\r\r\n--XyZ", "\r\n--XyZ8", "\r\n\r\n--Xy", "-\r"};
  for (const char* t : tails) {
    for (size_t split : {(size_t)1, (size_t)2, (size_t)3, (size_t)1000}) {
      const std::string data = std::string("hello") + t;
      MpScan s;
      CHECK(mpInit(&s, b, strlen(b)));
      Rec r;
      CHECK_EQ(scanIn(s, filePart(data, b), split, r), MP_DONE);
      CHECK(r.data == data);
      CHECK_EQ(r.starts, 1);
    }
  }
}
