// Host tests for logic/req_gate: the pre-parse gate in front of WebServer
// (review S4/C14). The stock parser runs in loop() and blocks on every
// readStringUntil(), so a client that drips bytes held the UI hostage with or
// without a password. The gate only ever PEEKS, never blocks, and lets a
// request through once it is complete and within bounds.
#include "minitest.h"
#include "logic/req_gate.h"
#include <string>

static const ReqGateLimits kLim = {
    /*lineMax*/ 512, /*headMax*/ 2048, /*headerMax*/ 24, /*bodyMax*/ 4096,
    /*uploadMax*/ 3200000, /*deadlineMs*/ 3000, /*uploadPath*/ "/update"};

static ReqGateResult run(const std::string& req, size_t avail = (size_t)-1,
                         uint32_t elapsed = 0) {
  const size_t peek = req.size() < kLim.headMax ? req.size() : kLim.headMax;
  if (avail == (size_t)-1) avail = req.size();
  return reqGateInspect(req.data(), peek, avail, elapsed, kLim);
}

TEST(complete_get_passes) {
  ReqGateResult r = run("GET /api/state HTTP/1.1\r\nHost: airradar.local\r\n\r\n");
  CHECK_EQ(r.verdict, RG_PASS);
  CHECK(!r.upload);
  r = run("GET / HTTP/1.0\r\n\r\n");
  CHECK_EQ(r.verdict, RG_PASS);
}

TEST(partial_head_waits_then_times_out) {
  const std::string part = "GET / HTTP/1.1\r\nHost: airradar.local\r\n";
  CHECK_EQ(run(part, part.size(), 100).verdict, RG_WAIT);
  ReqGateResult r = run(part, part.size(), kLim.deadlineMs);
  CHECK_EQ(r.verdict, RG_REJECT);
  CHECK_EQ(r.status, 408);
  const std::string line = "GET /api/sta";            // not even the request line yet
  CHECK_EQ(run(line, line.size(), 4).verdict, RG_WAIT);
  CHECK_EQ(run(line, line.size(), kLim.deadlineMs).status, 408);
  CHECK_EQ(run("", 0, 10).verdict, RG_WAIT);   // connected, nothing sent yet
  CHECK_EQ(run("", 0, kLim.deadlineMs).status, 408);
}

TEST(request_line_and_head_are_capped) {
  std::string longLine = "GET /" + std::string(kLim.lineMax, 'a');   // no CRLF yet
  ReqGateResult r = run(longLine);
  CHECK_EQ(r.verdict, RG_REJECT);
  CHECK_EQ(r.status, 414);
  std::string big = "GET / HTTP/1.1\r\nX-Pad: " + std::string(kLim.headMax, 'b');
  r = run(big);
  CHECK_EQ(r.verdict, RG_REJECT);
  CHECK_EQ(r.status, 431);
  std::string many = "GET / HTTP/1.1\r\n";
  for (unsigned i = 0; i <= kLim.headerMax; i++) many += "X-H: 1\r\n";
  many += "\r\n";
  r = run(many);
  CHECK_EQ(r.status, 431);
}

// lwIP's MSG_PEEK returns one received segment at most, so the gate can only
// ever see the head if it arrived in the first segment. When more bytes are
// queued behind a peek that holds no blank line, the head cannot be seen
// whole and is refused rather than waited on until the deadline.
TEST(head_split_across_segments_is_refused_not_waited_on) {
  const std::string part = "GET / HTTP/1.1\r\nHost: airradar.local\r\nX-A: 1";
  ReqGateResult r = run(part, part.size() + 400, 10);
  CHECK_EQ(r.verdict, RG_REJECT);
  CHECK_EQ(r.status, 431);
  const std::string line = "GET /aaaaaaaa";                // not even the line
  r = run(line, line.size() + 400, 10);
  CHECK_EQ(r.status, 414);
}

// --- the peek/FIONREAD race (v7.3.0 HIL) -----------------------------------------
// lwIP's tcpip thread runs on core 0 and loop() on core 1, so a segment can
// land between the gate's peek and its FIONREAD. The gate peeked first: the
// peek found nothing (EAGAIN, n = 0), the request arrived, FIONREAD counted
// it, and "more queued than peeked" read as a head cut at a segment boundary
// -- 414 for a 150-byte GET /api/state, 1 time in 400 on the panel. The fix
// is the gate's own rule that zero peeked bytes are never evidence of
// truncation: an empty peek has nothing to judge, so it waits (or gets 408
// at the deadline) whatever the count says and whichever order the two
// calls run in. That rule needs nothing from lwIP's internals.
static const std::string kStateGet =
    "GET /api/state HTTP/1.1\r\nHost: airradar.local\r\n"
    "Authorization: Basic YWRtaW46cGFzc3dvcmQ=\r\nConnection: close\r\n\r\n";

TEST(empty_peek_is_never_judged_truncated) {
  ReqGateResult r = reqGateInspect(kStateGet.data(), 0, kStateGet.size(), 1, kLim);
  CHECK_EQ(r.verdict, RG_WAIT);                          // was 414
  for (size_t avail : {(size_t)1, (size_t)150, kLim.lineMax, kLim.lineMax + 1, kLim.headMax,
                       kLim.headMax * 4, (size_t)-2}) {
    r = reqGateInspect(kStateGet.data(), 0, avail, kLim.deadlineMs - 1, kLim);
    CHECK_EQ(r.verdict, RG_WAIT);
    r = reqGateInspect(kStateGet.data(), 0, avail, kLim.deadlineMs, kLim);
    CHECK_EQ(r.verdict, RG_REJECT);                      // still bounded by the deadline
    CHECK_EQ(r.status, 408);
  }
}

// The reproduction's shape: a request that arrives in ONE segment. Whatever
// the timing, the peek sees none of it or all of it, and FIONREAD (sampled
// before or after, clamped or not) sees anything from 0 to all of it. None of
// those readings may refuse it.
TEST(one_segment_request_is_never_refused_at_any_timing) {
  const size_t len = kStateGet.size();
  for (size_t avail = 0; avail <= len + 1; avail++) {
    for (uint32_t t : {0u, 4u, kLim.deadlineMs - 1}) {
      ReqGateResult r = reqGateInspect(kStateGet.data(), 0, avail, t, kLim);
      CHECK_EQ(r.verdict, RG_WAIT);
      r = reqGateInspect(kStateGet.data(), len, avail, t, kLim);
      CHECK_EQ(r.verdict, RG_PASS);
    }
  }
}

// reqGateAvail: what web_gate passes as avail. The FIONREAD count, raised to
// the peek when the peek saw more (bytes that landed after the count) or
// when the count is unusable. Never lowered: a count above the peek is the
// one piece of evidence that a head was split across segments.
TEST(avail_is_the_count_raised_to_the_peek) {
  CHECK_EQ(reqGateAvail(false, 500, 150), (size_t)150);   // FIONREAD failed: count ignored
  CHECK_EQ(reqGateAvail(false, -1, 0), (size_t)0);
  CHECK_EQ(reqGateAvail(true, -1, 150), (size_t)150);     // negative count
  CHECK_EQ(reqGateAvail(true, -2147483647L - 1, 0), (size_t)0);
  CHECK_EQ(reqGateAvail(true, 100, 150), (size_t)150);    // less: arrived after the count
  CHECK_EQ(reqGateAvail(true, 0, 150), (size_t)150);
  CHECK_EQ(reqGateAvail(true, 150, 150), (size_t)150);    // equal
  CHECK_EQ(reqGateAvail(true, 400, 150), (size_t)400);    // greater: kept, never lowered
  CHECK_EQ(reqGateAvail(true, 7, 0), (size_t)7);          // counted, peek empty: kept
  CHECK_EQ(reqGateAvail(true, 0, 0), (size_t)0);
}

// The clamp and the gate together, as web_gate runs them.
TEST(gate_through_the_clamp) {
  const std::string part = "GET / HTTP/1.1\r\nHost: airradar.local\r\nX-A";
  const size_t n = part.size();
  // A failed FIONREAD turns split-head detection off for that pass: the
  // split head waits (408 at the deadline) instead of 431 at once.
  CHECK_EQ(reqGateInspect(part.data(), n, reqGateAvail(false, 0, n), 4, kLim).verdict, RG_WAIT);
  CHECK_EQ(reqGateInspect(part.data(), n, reqGateAvail(false, 0, n), kLim.deadlineMs, kLim)
               .status, 408);
  // The same head with a good count behind it is refused at once.
  CHECK_EQ(reqGateInspect(part.data(), n, reqGateAvail(true, (long)n + 400, n), 4, kLim)
               .status, 431);
  // Counted before the peek, the rest landing in between: n > count, raised, waits.
  CHECK_EQ(reqGateInspect(part.data(), n, reqGateAvail(true, 10, n), 4, kLim).verdict, RG_WAIT);
  // The old order's race: counted, peek empty. The gate waits, not 414.
  CHECK_EQ(reqGateInspect(kStateGet.data(), 0, reqGateAvail(true, (long)kStateGet.size(), 0),
                          4, kLim).verdict, RG_WAIT);
}

// What must NOT change: a peek that holds bytes, with more queued behind it,
// is a head split across segments. lwIP pins the peek to the first queued
// pbuf (sockets.c: "@todo: do we need to support peeking more than one
// pbuf?"), so waiting can never show the rest -- refused at once, by any
// size of excess, exactly as before. With the count taken after the peek
// this shape could also be a race, but only one pass early: the next pass
// reads the same pinned segment and the same longer queue, and reaches the
// same verdict. Taking the count first (web_gate.cpp) removes even that.
TEST(nonempty_truncated_peek_is_still_refused) {
  const std::string line = "GET /api/sta";
  for (size_t extra : {(size_t)1, (size_t)140, (size_t)4000}) {
    ReqGateResult r = run(line, line.size() + extra, 4);
    CHECK_EQ(r.verdict, RG_REJECT);
    CHECK_EQ(r.status, 414);
    const std::string head = "GET /api/state HTTP/1.1\r\nHost: airradar.local\r\nX-A";
    r = run(head, head.size() + extra, 4);
    CHECK_EQ(r.verdict, RG_REJECT);
    CHECK_EQ(r.status, 431);
  }
  // The slow drip: one byte a segment. The second byte refuses the first.
  ReqGateResult r = reqGateInspect("G", 1, 2, 0, kLim);
  CHECK_EQ(r.status, 414);
  r = reqGateInspect("GET / HTTP/1.1\r\nH", 17, 18, 0, kLim);
  CHECK_EQ(r.status, 431);
}

// The caps are exact at the boundary, and independent of the count: a line
// of exactly lineMax with no CRLF is 414 and one byte short waits; a peek of
// exactly headMax with no blank line is 431. Neither waits for the deadline.
TEST(line_and_head_caps_are_exact_at_the_boundary) {
  const std::string longLine = "GET /" + std::string(kLim.lineMax - 5, 'a');
  CHECK_EQ(longLine.size(), kLim.lineMax);
  for (size_t avail : {(size_t)0, longLine.size(), longLine.size() + 1}) {
    ReqGateResult r = reqGateInspect(longLine.data(), longLine.size(), avail, 0, kLim);
    CHECK_EQ(r.verdict, RG_REJECT);
    CHECK_EQ(r.status, 414);
  }
  const std::string almost = longLine.substr(0, kLim.lineMax - 1);
  CHECK_EQ(reqGateInspect(almost.data(), almost.size(), almost.size(), 0, kLim).verdict,
           RG_WAIT);                                     // one short of the cap: not yet
  std::string full = "GET / HTTP/1.1\r\nX-Pad: ";
  full += std::string(kLim.headMax - full.size(), 'b');
  CHECK_EQ(full.size(), kLim.headMax);
  for (size_t avail : {(size_t)0, full.size(), full.size() + 1}) {
    ReqGateResult r = reqGateInspect(full.data(), full.size(), avail, 0, kLim);
    CHECK_EQ(r.verdict, RG_REJECT);
    CHECK_EQ(r.status, 431);
  }
}

TEST(malformed_request_line_is_refused) {
  CHECK_EQ(run("garbage\r\n\r\n").status, 400);
  CHECK_EQ(run("GET noslash HTTP/1.1\r\n\r\n").status, 400);
  CHECK_EQ(run("get / HTTP/1.1\r\n\r\n").status, 400);
  CHECK_EQ(run("GET / HTTP/1.1\r\nno-colon-here\r\n\r\n").status, 400);
}

TEST(small_body_must_be_complete_before_parse) {
  const std::string head =
      "POST /save HTTP/1.1\r\nHost: x\r\nContent-Length: 11\r\n"
      "Content-Type: application/x-www-form-urlencoded\r\n\r\n";
  CHECK_EQ(run(head + "lat=1", head.size() + 5, 50).verdict, RG_WAIT);
  CHECK_EQ(run(head + "lat=1", head.size() + 5, kLim.deadlineMs).status, 408);
  ReqGateResult r = run(head + "lat=1&lon=2");
  CHECK_EQ(r.verdict, RG_PASS);
  CHECK_EQ(r.contentLength, (size_t)11);
  CHECK_EQ(r.headLen, head.size());
}

// The reviewer's scenario: POST with Content-Length: 1000000, then drip.
TEST(oversized_body_refused_before_any_byte_is_parsed) {
  ReqGateResult r = run("POST /save HTTP/1.1\r\nContent-Length: 1000000\r\n\r\n");
  CHECK_EQ(r.verdict, RG_REJECT);
  CHECK_EQ(r.status, 413);
  r = run("POST /save HTTP/1.1\r\nContent-Length: 4097\r\n\r\n");
  CHECK_EQ(r.status, 413);
  r = run("POST /save HTTP/1.1\r\ncontent-length: 99999999999999\r\n\r\n");
  CHECK_EQ(r.status, 413);
  // 2^32 + 5: on the 32-bit target a length that wrapped would read as 5.
  r = run("POST /save HTTP/1.1\r\nContent-Length: 4294967301\r\n\r\n");
  CHECK_EQ(r.status, 413);
}

TEST(content_length_must_be_one_clean_number) {
  CHECK_EQ(run("POST /save HTTP/1.1\r\nContent-Length: 12abc\r\n\r\n").status, 400);
  CHECK_EQ(run("POST /save HTTP/1.1\r\nContent-Length: -1\r\n\r\n").status, 400);
  CHECK_EQ(run("POST /save HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab")
               .status, 400);
  // WebServer cannot read a chunked request body, so it would have waited on it.
  CHECK_EQ(run("POST /save HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n").status, 501);
}

TEST(upload_passes_after_head_and_reports_auth) {
  const std::string head =
      "POST /update HTTP/1.1\r\nHost: x\r\nAuthorization: Basic YWRtaW46cGFzc3dvcmQ=\r\n"
      "Content-Type: multipart/form-data; boundary=zz\r\nContent-Length: 1700000\r\n\r\n";
  ReqGateResult r = run(head, head.size());
  CHECK_EQ(r.verdict, RG_PASS);
  CHECK(r.upload);
  CHECK_EQ(std::string(head.data() + r.authOff, r.authLen),
           std::string("Basic YWRtaW46cGFzc3dvcmQ="));
  r = run("POST /update?x=1 HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n");
  CHECK_EQ(r.status, 413);                              // bigger than the app slot
  r = run("GET /update HTTP/1.1\r\n\r\n");
  CHECK(!r.upload);                                     // only a body method uploads
  r = run("POST /updates HTTP/1.1\r\nContent-Length: 1\r\n\r\nx");
  CHECK(!r.upload);
}

TEST(get_ignores_body_length) {
  // The core never reads a GET body, so the gate must not wait for one.
  ReqGateResult r = run("GET / HTTP/1.1\r\nContent-Length: 50\r\n\r\n");
  CHECK_EQ(r.verdict, RG_PASS);
}

TEST(basic_auth_matching) {
  CHECK(basicAuthMatches("Basic YWRtaW46cGFzc3dvcmQ=", 26, "admin", "password"));
  CHECK(basicAuthMatches("basic YWRtaW46cGFzc3dvcmQ=", 26, "admin", "password"));
  CHECK(!basicAuthMatches("Basic YWRtaW46cGFzc3dvcmQ=", 26, "admin", "passwore"));
  CHECK(!basicAuthMatches("Basic YWRtaW46cGFzc3dvcmQ", 25, "admin", "password"));
  CHECK(!basicAuthMatches("Bearer YWRtaW46cGFzc3dvcmQ=", 27, "admin", "password"));
  CHECK(!basicAuthMatches("", 0, "admin", "password"));
  CHECK(!basicAuthMatches(nullptr, 0, "admin", "password"));
  // 1, 2 and 3 byte tails exercise every base64 padding case.
  CHECK(basicAuthMatches("Basic YWRtaW46YWJjZA==", 22, "admin", "abcd"));
  CHECK(basicAuthMatches("Basic YWRtaW46YWJjZGU=", 22, "admin", "abcde"));
  CHECK(basicAuthMatches("Basic YWRtaW46YWJjZGVm", 22, "admin", "abcdef"));
}

// --- review R3-S1 ---------------------------------------------------------------
// The stock parser reads a multipart/* body with _parseForm, BEFORE any handler
// or guard() runs. Its loops wait 5 s per empty read and only end on a boundary
// line they recognise, so an unauthenticated client wedged loop() for 20 s per
// request (empty body) or for good (a boundary line then anything else). The
// four bodies are the reviewer's host reproduction (scratch/sec-r3/parse,
// private working notes, not published):
// against the real _parseForm they gave 4 timed-out reads, then "never
// returns" twice, and one well-formed control. Every one of them must now be
// refused at the gate on every route but /update.
static std::string formPost(const char* path, const std::string& body,
                            const char* type = "multipart/form-data; boundary=B") {
  return std::string("POST ") + path + " HTTP/1.1\r\nHost: airradar.local\r\nContent-Type: " +
         type + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

TEST(multipart_is_refused_off_the_upload_route) {
  const std::string bodies[] = {
      "",                                                                    // 20 s
      "--B\r\nX\r\n",                                                        // never returns
      "--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n",     // never returns
      "--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n--B--\r\n",  // control
  };
  for (const char* path : {"/save", "/api/select", "/api/config", "/forget", "/nope"}) {
    for (const std::string& b : bodies) {
      ReqGateResult r = run(formPost(path, b));
      CHECK_EQ(r.verdict, RG_REJECT);
      CHECK_EQ(r.status, 415);
    }
  }
}

// The core matches "multipart/" case-sensitively, so MULTIPART/ would be read
// as a plain body; refusing it too costs nothing. Whitespace, a second
// Content-Type (the core keeps the LAST one) and the other body methods
// must not get one through either.
TEST(multipart_refusal_is_not_fooled_by_spelling_or_repeats) {
  CHECK_EQ(run(formPost("/save", "", "MULTIPART/form-data; boundary=B")).status, 415);
  CHECK_EQ(run(formPost("/save", "", "Multipart/Mixed; boundary=B")).status, 415);
  const std::string two =
      "POST /save HTTP/1.1\r\nContent-Type: text/plain\r\ncontent-type:   multipart/form-data; "
      "boundary=B\r\nContent-Length: 0\r\n\r\n";
  CHECK_EQ(run(two).status, 415);
  for (const char* m : {"PUT", "PATCH", "DELETE"}) {
    const std::string req = std::string(m) +
        " /save HTTP/1.1\r\nContent-Type: multipart/form-data; boundary=B\r\nContent-Length: 0\r\n\r\n";
    CHECK_EQ(run(req).status, 415);
  }
}

// What the console actually sends still passes, and a GET's Content-Type is
// irrelevant because the core never reads a GET body.
TEST(urlencoded_and_plain_bodies_still_pass) {
  CHECK_EQ(run(formPost("/save", "lbl=1", "application/x-www-form-urlencoded")).verdict, RG_PASS);
  CHECK_EQ(run(formPost("/api/select", "{}", "application/json")).verdict, RG_PASS);
  CHECK_EQ(run(formPost("/api/select", "x", "text/plain")).verdict, RG_PASS);
  const std::string noType = "POST /save HTTP/1.1\r\nContent-Length: 1\r\n\r\nx";
  CHECK_EQ(run(noType).verdict, RG_PASS);
  const std::string get =
      "GET / HTTP/1.1\r\nContent-Type: multipart/form-data; boundary=B\r\n\r\n";
  CHECK_EQ(run(get).verdict, RG_PASS);
  ReqGateResult up = run(formPost("/update", "", "multipart/form-data; boundary=B"));
  CHECK_EQ(up.verdict, RG_PASS);
  CHECK(up.upload);
}

// --- review R3-S7 (and the /update half of R3-S1) -------------------------------
// /update no longer goes through the stock parser at all: web_gate serves it
// with logic/multipart under deadlines. So the gate is now the whole of the
// head check for that route -- every decision the stock parser and authed()
// used to make from the head has to be makeable from what the gate reports.
static std::string upHead(const std::string& extra,
                          const char* type = "multipart/form-data; boundary=zz",
                          const char* method = "POST", bool length = true) {
  return std::string(method) + " /update HTTP/1.1\r\nHost: airradar.local\r\n" +
         (type ? std::string("Content-Type: ") + type + "\r\n" : std::string()) +
         (length ? "Content-Length: 1700000\r\n" : "") + extra + "\r\n";
}

TEST(upload_head_rules) {
  CHECK_EQ(run(upHead("")).verdict, RG_PASS);
  // Only POST is served: PUT /update used to reach _parseForm unauthenticated.
  for (const char* m : {"PUT", "PATCH", "DELETE"})
    CHECK_EQ(run(upHead("", "multipart/form-data; boundary=zz", m)).status, 405);
  CHECK_EQ(run(upHead("", "multipart/form-data; boundary=zz", "POST", false)).status, 411);
  CHECK_EQ(run(upHead("", nullptr)).status, 415);
  CHECK_EQ(run(upHead("", "application/octet-stream")).status, 415);
  CHECK_EQ(run(upHead("", "multipart/mixed; boundary=zz")).status, 415);
  CHECK_EQ(run(upHead("", "multipart/form-data")).status, 400);              // no boundary
  CHECK_EQ(run(upHead("", "multipart/form-data; boundary=a\"b")).status, 400);  // bad bchar
  const std::string tooLong = "multipart/form-data; boundary=" + std::string(71, 'b');
  CHECK_EQ(run(upHead("", tooLong.c_str())).status, 400);                   // RFC 2046: 70
  // Exactly one Content-Type, and one of each header the pre-auth reads: a
  // repeat would let the gate and the check read different values.
  CHECK_EQ(run(upHead("Content-Type: multipart/form-data; boundary=yy\r\n")).status, 400);
  for (const char* h : {"Host: evil.example\r\n", "Origin: http://a\r\n",
                        "Sec-Fetch-Site: same-origin\r\n", "Sec-Fetch-Mode: navigate\r\n",
                        "Sec-Fetch-Dest: document\r\n", "Authorization: Basic eA==\r\n"}) {
    std::string twice = upHead(std::string(h) + h);
    if (std::string(h).rfind("Host", 0) == 0) twice = upHead(h);   // upHead already has one
    CHECK_EQ(run(twice).status, 400);
  }
}

TEST(upload_head_reports_what_the_preauth_needs) {
  const std::string head = upHead(
      "Origin: http://airradar.local\r\nSec-Fetch-Site: same-origin\r\n"
      "Sec-Fetch-Mode: navigate\r\nSec-Fetch-Dest: document\r\n"
      "Authorization: Basic YWRtaW46cA==\r\n",
      "multipart/form-data; boundary=\"----Wk 9\"");
  ReqGateResult r = run(head);
  CHECK_EQ(r.verdict, RG_PASS);
  CHECK(r.upload);
  auto at = [&](ReqSpan s) { return std::string(head.data() + s.off, s.len); };
  CHECK(at(r.host) == "airradar.local");
  CHECK(at(r.origin) == "http://airradar.local");
  CHECK(at(r.fetchSite) == "same-origin");
  CHECK(at(r.fetchMode) == "navigate");
  CHECK(at(r.fetchDest) == "document");
  CHECK(at(r.boundary) == "----Wk 9");
  CHECK(std::string(head.data() + r.authOff, r.authLen) == "Basic YWRtaW46cA==");
  CHECK_EQ(r.contentLength, (size_t)1700000);
  // Absent headers are empty spans, which the pre-auth reads as "not sent".
  ReqGateResult bare = run("POST /update HTTP/1.1\r\nContent-Type: multipart/form-data; "
                           "boundary=zz\r\nContent-Length: 5\r\n\r\n");
  CHECK_EQ(bare.verdict, RG_PASS);
  CHECK_EQ(bare.host.len, (size_t)0);
  CHECK_EQ(bare.origin.len, (size_t)0);
  CHECK_EQ(bare.fetchSite.len, (size_t)0);
}

// --- review R4-S1 -------------------------------------------------------------
// The R3-S1 refusal tested for "multipart/" after skipping SP and HT. The core
// skips every isspace() byte (String::trim), so "Content-Type: <SP><VT>multi
// part/..." passed the gate and reached _parseForm: the round-3 freeze again,
// without credentials. Two rules replace the blacklist. A body type off
// /update must be one of the few the console and API send, compared after the
// core's own trimming (a whitelist cannot miss a spelling it never heard of).
// And the head must be framed the way both parsers agree on: the core reads a
// line up to '\r' and then DISCARDS up to '\n', so a bare CR could hide a
// whole header line from the gate that the core then reads.
static std::string ctPost(const std::string& ct, const char* path = "/api/select") {
  return std::string("POST ") + path + " HTTP/1.1\r\nHost: x\r\nContent-Type:" + ct +
         "\r\nContent-Length: 0\r\n\r\n";
}

TEST(r4_whitespace_before_multipart_is_refused) {
  // The reviewer's heads (scratch/sec-r4/gate/t.cpp: private working notes,
  // not published): PASS on rc3.
  for (const char* ws : {" \x0b", " \x0c", "\x0b", "\x0c", "\x0b\x0c ", " \n", "\r"}) {
    for (const char* path : {"/api/select", "/save", "/nope"}) {
      ReqGateResult r = run(ctPost(std::string(ws) + "multipart/form-data; boundary=B", path));
      CHECK_EQ(r.verdict, RG_REJECT);
    }
  }
}

TEST(r4_a_bare_cr_cannot_hide_a_header_line) {
  // The core reads "X-A: 1", discards "junk\n", then reads the Content-Type.
  const std::string hidden =
      "POST /save HTTP/1.1\r\nHost: x\r\nX-A: 1\rjunk\nContent-Type: multipart/form-data; "
      "boundary=B\r\nContent-Length: 0\r\n\r\n";
  CHECK_EQ(run(hidden).status, 400);
  CHECK_EQ(run("POST /save HTTP/1.1\r\nHost: x\nX: 1\r\nContent-Length: 0\r\n\r\n").status, 400);
  CHECK_EQ(run("GET / HTTP/1.1\r\nX: a\x01" "b\r\n\r\n").status, 400);   // any CTL but HT
  CHECK_EQ(run("GET / HTTP/1.1\r\nX: a\x7f\r\n\r\n").status, 400);
  CHECK_EQ(run(std::string("GET / HTTP/1.1\r\nX: a") + '\0' + "b\r\n\r\n").status, 400);
  // HT and obs-text stay legal, as RFC 9110 has them.
  CHECK_EQ(run("GET / HTTP/1.1\r\nX:\ta\tb\r\nY: caf\xe9\r\n\r\n").verdict, RG_PASS);
}

TEST(r4_body_types_are_a_whitelist) {
  for (const char* ok : {" application/x-www-form-urlencoded", " application/json",
                         " application/json; charset=utf-8", " text/plain;charset=UTF-8",
                         " TEXT/PLAIN", "", " ", "\t", " application/x-www-form-urlencoded "}) {
    ReqGateResult r = run(ctPost(ok));
    CHECK_EQ(r.verdict, RG_PASS);
  }
  for (const char* no : {" image/png", " application/octet-stream", " multipart/form-data",
                         " application/x-www-form-urlencodedx", " text/plainx",
                         " application/jsonp", " text/html", " x", " ;", " message/http"}) {
    ReqGateResult r = run(ctPost(no));
    CHECK_EQ(r.verdict, RG_REJECT);
    CHECK_EQ(r.status, 415);
  }
  // Every Content-Type counts: the core keeps a multipart one through a later
  // unknown type, so one bad copy refuses the request.
  const std::string two = "POST /save HTTP/1.1\r\nContent-Type: application/json\r\n"
                          "Content-Type: image/png\r\nContent-Length: 0\r\n\r\n";
  CHECK_EQ(run(two).status, 415);
  // The core's trim is isspace(): SP, HT, LF, VT, FF, CR -- all of it, at both ends.
  CHECK(reqBodyTypeAllowed("\x0b\x0c application/json \x0b", 21));
  CHECK(!reqBodyTypeAllowed("\x0b multipart/form-data", 21));
  CHECK(reqBodyTypeAllowed("", 0));
  CHECK(!reqBodyTypeAllowed("text/plai", 9));
  // Off-route only: a GET never has its body read, and /update has its own rules.
  CHECK_EQ(run("GET / HTTP/1.1\r\nContent-Type: image/png\r\n\r\n").verdict, RG_PASS);
}
