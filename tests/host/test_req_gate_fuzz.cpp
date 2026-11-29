// R4-S1 regression: a differential fuzz of the gate against a model of the
// core's own header loop (WebServer/Parsing.cpp _parseRequest, core 3.3.10),
// after the reviewer's scratch/sec-r4/gate/fz.cpp (private working notes,
// not published). For every head the gate
// PASSES off /update with a body method, the core must not set isForm --
// i.e. must never reach _parseForm. The counter must read 0.
#include "minitest.h"
#include "logic/req_gate.h"
#include <ctype.h>
#include <stdio.h>
#include <random>
#include <stdlib.h>
#include <string.h>
#include <string>

namespace {
const ReqGateLimits kL = {1024, 1436, 32, 4096, 3145728 + 8192, 2000, "/update"};

// Stream::readStringUntil over the head: up to `t`, consuming it.
std::string readUntil(const std::string& h, size_t* pos, char t) {
  std::string s;
  while (*pos < h.size()) {
    const char c = h[(*pos)++];
    if (c == t) break;
    s += c;
  }
  return s;
}
// String::trim(): isspace() at both ends. A String's c_str() view ends at NUL.
std::string trimmed(std::string s) {
  s = std::string(s.c_str());
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a])) a++;
  while (b > a && isspace((unsigned char)s[b - 1])) b--;
  return s.substr(a, b - a);
}
// Would the core set isForm for this request?
bool coreReadsMultipart(const std::string& h) {
  size_t pos = 0;
  const std::string reqLine = readUntil(h, &pos, '\r');
  readUntil(h, &pos, '\n');
  const std::string m = reqLine.substr(0, reqLine.find(' '));
  if (m != "POST" && m != "PUT" && m != "PATCH" && m != "DELETE") return false;
  bool isForm = false;
  while (pos < h.size()) {
    std::string line = readUntil(h, &pos, '\r');
    readUntil(h, &pos, '\n');
    line = std::string(line.c_str());
    if (line.empty()) break;
    const size_t colon = line.find(':');
    if (colon == std::string::npos) break;
    if (strcasecmp(line.substr(0, colon).c_str(), "Content-Type")) continue;
    const std::string v = trimmed(line.substr(colon + 1));
    if (v.compare(0, 10, "text/plain") == 0) isForm = false;
    else if (v.compare(0, 33, "application/x-www-form-urlencoded") == 0) isForm = false;
    else if (v.compare(0, 10, "multipart/") == 0) isForm = true;
  }
  return isForm;
}
// The gate's answer at other FIONREAD counts, against its answer at
// avail == n (r). An empty peek always waits, whatever the count (the
// peek/FIONREAD race fix). A count of 0 -- below n, which web_gate's clamp
// never passes, so the harshest reading -- can only hold a body back: the
// same refusal, or WAIT where r passed. A count above n can only complete a
// body or expose a split head: the same refusal, the same pass, or, where r
// waited, a pass or a 414/431.
// A failed count cell, for the report: the peek length and count it ran at,
// what it answered, and what the avail == n reading answered.
struct CountMiss {
  const char* rule;
  size_t n, avail;
  ReqGateResult got;
};

bool countAgrees(const char* b, size_t n, const ReqGateResult& r, std::mt19937_64& cnt,
                 CountMiss* miss) {
  const size_t over = n + 1 + (size_t)(cnt() % 3000);
  auto fail = [&](const char* rule, size_t pn, size_t av, const ReqGateResult& got) {
    *miss = {rule, pn, av, got};
    return false;
  };
  ReqGateResult e = reqGateInspect(b, 0, over, 0, kL);
  if (e.verdict != RG_WAIT) return fail("empty peek must wait", 0, over, e);
  e = reqGateInspect(b, 0, 0, 0, kL);
  if (e.verdict != RG_WAIT) return fail("empty peek must wait", 0, 0, e);
  const ReqGateResult z = reqGateInspect(b, n, 0, 0, kL);
  if (r.verdict == RG_REJECT) {
    if (z.verdict != RG_REJECT || z.status != r.status)
      return fail("count 0 must keep the refusal", n, 0, z);
  } else if (z.verdict == RG_REJECT || (z.verdict == RG_PASS && r.verdict != RG_PASS)) {
    return fail("count 0 may only hold a body back", n, 0, z);
  }
  if (!n) return true;
  const ReqGateResult o = reqGateInspect(b, n, over, 0, kL);
  bool ok;
  if (r.verdict == RG_REJECT) ok = o.verdict == RG_REJECT && o.status == r.status;
  else if (r.verdict == RG_PASS) ok = o.verdict == RG_PASS;
  else ok = o.verdict == RG_WAIT || o.verdict == RG_PASS ||
            (o.verdict == RG_REJECT && (o.status == 414 || o.status == 431));
  return ok || fail("count above n broke the oracle", n, over, o);
}

// One line per failed cell: enough to rebuild the input by hand. The head is
// summarised (length, then up to 48 bytes in hex), never printed raw.
void reportMiss(const CountMiss& m, const char* b, size_t len, const ReqGateResult& ref) {
  char hex[48 * 2 + 1];
  const size_t shown = len < 48 ? len : 48;
  for (size_t i = 0; i < shown; i++)
    snprintf(hex + 2 * i, 3, "%02x", (unsigned char)b[i]);
  hex[2 * shown] = 0;
  fprintf(stderr,
          "  count cell: %s: peek n=%zu avail=%zu -> verdict %d status %d "
          "(avail==n: verdict %d status %d); head %zu B: %s%s\n",
          m.rule, m.n, m.avail, (int)m.got.verdict, m.got.status, (int)ref.verdict,
          ref.status, len, hex, len > shown ? "..." : "");
}
}  // namespace

TEST(r4_gate_never_passes_what_the_core_reads_as_multipart) {
  const char* seeds[] = {
      "POST /save HTTP/1.1\r\nHost: a\r\nContent-Type: application/x-www-form-urlencoded\r\n"
      "Content-Length: 4\r\n\r\nlat=",
      "POST /api/select HTTP/1.1\r\nHost: x\r\nContent-Type: \x0bmultipart/form-data; "
      "boundary=B\r\nContent-Length: 0\r\n\r\n",
      "PUT /nope HTTP/1.1\r\nX-A: 1\r\nContent-Type: text/plain\r\nContent-Length: 0\r\n\r\n",
      "POST /update HTTP/1.1\r\nHost: a\r\nContent-Type: multipart/form-data; boundary=B\r\n"
      "Content-Length: 9\r\n\r\n--B--",
  };
  static const char kIns[] = " \t\x0b\x0c\r\n:;=\"\0";
  std::mt19937_64 rng(4);
  auto rnd = [&](uint64_t n) { return n ? rng() % n : 0; };
  long passed = 0, bodyPasses = 0, coreMultipart = 0;
  // The count is varied off its own generator, so the head stream above is
  // the one this fuzz has always drawn.
  std::mt19937_64 cnt(34);
  long countCells = 0, countBad = 0;
  for (long it = 0; it < 400000; it++) {
    std::string h = seeds[rnd(4)];
    for (size_t j = 0, k = rnd(6); j < k && !h.empty(); j++) {
      const size_t p = rnd(h.size());
      switch (rnd(6)) {
        case 0: h[p] = (char)rnd(256); break;
        case 1: h.erase(p, 1 + rnd(8)); break;
        case 2: h.insert(p, 1, kIns[rnd(sizeof(kIns))]); break;
        case 3: h.insert(p, "Content-Type: multipart/x\r\n"); break;
        case 4: h.insert(p, std::string("\r") + "Content-Type:" + kIns[rnd(5)] + "multipart/x"); break;
        default: h.resize(p + 1);
      }
    }
    const size_t n = h.size();
    char* b = (char*)malloc(n ? n : 1);                  // heap-exact, for ASan
    memcpy(b, h.data(), n);
    const ReqGateResult r = reqGateInspect(b, n, n, 0, kL);
    if (it % 4 == 0) {
      countCells++;
      CountMiss miss = {};
      if (!countAgrees(b, n, r, cnt, &miss) && ++countBad <= 3) reportMiss(miss, b, n, r);
    }
    free(b);
    if (r.verdict != RG_PASS) continue;
    passed++;
    if (r.upload) continue;                              // never given to the core (R3-S7)
    const std::string head = h.substr(0, r.headLen);
    if (coreReadsMultipart(head + "\r\n")) coreMultipart++;
    else if (head.compare(0, 4, "POST") == 0 || head.compare(0, 3, "PUT") == 0) bodyPasses++;
  }
  CHECK(passed > 1000);                                   // the fuzz reaches the parser at all
  CHECK(bodyPasses > 1000);
  CHECK_EQ(coreMultipart, 0L);
  CHECK(countCells > 90000);
  CHECK_EQ(countBad, 0L);
}
