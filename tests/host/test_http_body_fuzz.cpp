// A differential fuzz of logic/http_body's chunked decoder against a
// reference written the plain way (whole lines, std::string), docs/TESTING.md
// 4.8. The oracle, chunkFuzzOne(), checks for every input:
//   - the decoder and the reference agree on whether the body is complete,
//     and on every data byte let through (so no framing byte is ever data);
//   - a complete body consumed exactly up to its final LF, never past it;
//   - no more data than the limit, and never more input than given;
//   - splitting the input anywhere gives the same answer as one call.
// It runs here as a seeded mutation loop, and is the libFuzzer entry under
// -DAR_LIBFUZZER (tests/host/fuzz_chunked.cpp drives it). Synthetic only.
#include <stdlib.h>
#include <string.h>
#include <random>
#include <string>
#include <vector>
#include "config.h"
#include "logic/http_body.h"
#ifndef AR_LIBFUZZER
#include "minitest.h"
#endif

namespace {

struct Ref {
  bool done = false;
  std::string out;
  size_t end = 0;       // input consumed when done
};

bool isHex(unsigned char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
int hexVal(unsigned char c) {
  return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
}
bool fieldByte(unsigned char c) { return c == '\t' || (c >= 0x20 && c != 0x7f); }

// The body as RFC 9112 7.1 reads it, with this firmware's limits. Every data
// byte of a chunk whose size line was valid is output as far as the input
// reaches, as the streaming decoder does.
Ref refDecode(const std::string& s, uint32_t limit) {
  Ref r;
  size_t p = 0;
  uint64_t total = 0;
  for (;;) {
    const size_t cr = s.find('\r', p);
    if (cr == std::string::npos) return r;
    const std::string line = s.substr(p, cr - p);
    if (line.size() > AR_HTTP_CHUNK_LINE_MAX) return r;
    size_t i = 0;
    uint64_t size = 0;
    while (i < line.size() && isHex((unsigned char)line[i])) {
      size = size * 16 + (uint64_t)hexVal((unsigned char)line[i]);
      if (size > limit) size = (uint64_t)limit + 1;   // saturate: it is too big anyway
      i++;
    }
    if (i == 0) return r;
    if (i < line.size()) {
      while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
      if (i == line.size() || line[i] != ';') return r;
      for (i++; i < line.size(); i++)
        if (!fieldByte((unsigned char)line[i])) return r;
    }
    if (total + size > limit) return r;
    if (cr + 1 >= s.size() || s[cr + 1] != '\n') return r;
    p = cr + 2;
    if (size == 0) break;
    total += size;
    const size_t have = s.size() - p < size ? s.size() - p : (size_t)size;
    r.out.append(s, p, have);
    if (have < size) return r;
    p += size;
    if (s.compare(p, 2, "\r\n") != 0) return r;
    p += 2;
  }
  size_t trailer = 0;
  for (;;) {
    const size_t cr = s.find('\r', p);
    if (cr == std::string::npos) return r;
    const std::string line = s.substr(p, cr - p);
    if (cr + 1 >= s.size() || s[cr + 1] != '\n') return r;
    if (line.empty()) { r.done = true; r.end = cr + 2; return r; }
    for (unsigned char c : line) if (!fieldByte(c)) return r;
    trailer += line.size() + 2;
    if (trailer > AR_HTTP_TRAILER_MAX) return r;
    p = cr + 2;
  }
}

struct Got { bool done; std::string out; size_t used; bool broken; };

Got decodeIn(const std::string& s, uint32_t limit, size_t split) {
  ChunkDecoder d;
  chunkInit(d, limit);
  std::vector<uint8_t> out(s.size() + 1);
  size_t u1 = 0, u2 = 0;
  const uint8_t* in = (const uint8_t*)s.data();
  const size_t n1 = chunkDecode(d, in, split, &u1, out.data(), out.size());
  size_t n2 = 0;
  if (u1 == split) n2 = chunkDecode(d, in + split, s.size() - split, &u2, out.data() + n1,
                                    out.size() - n1);
  if (!chunkDone(d) && !chunkFailed(d)) chunkFeed(d, -1);
  // After the end of input exactly one of done and failed holds.
  return {chunkDone(d), std::string((const char*)out.data(), n1 + n2), u1 + u2,
          chunkDone(d) == chunkFailed(d)};
}

}  // namespace

// True when every property holds for this input.
bool chunkFuzzOne(const uint8_t* data, size_t size) {
  if (size == 0) return true;
  // The first byte picks the limit, so tiny limits get exercised too.
  const uint32_t limit = data[0] < 200 ? (uint32_t)data[0] : (uint32_t)AR_FEED_BODY_MAX_BYTES;
  const std::string s((const char*)data + 1, size - 1);
  const Ref want = refDecode(s, limit);
  const Got whole = decodeIn(s, limit, s.size());
  if (whole.broken) return false;
  if (whole.done != want.done || whole.out != want.out) return false;
  if (whole.out.size() > limit || whole.used > s.size()) return false;
  if (whole.done && whole.used != want.end) return false;
  const size_t split = s.empty() ? 0 : (size_t)data[0] % (s.size() + 1);
  const Got two = decodeIn(s, limit, split);
  return !two.broken && two.done == whole.done && two.out == whole.out && two.used == whole.used;
}

#ifdef AR_LIBFUZZER
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (!chunkFuzzOne(data, size)) abort();
  return 0;
}
#else
namespace {
const char kAlpha[] = "0123456789abcdefABCDEF;= \t\r\nxZ\"\x01\x7f\x80";

std::string mutate(std::string s, std::mt19937& rng) {
  const int ops = 1 + (int)(rng() % 4);
  for (int k = 0; k < ops; k++) {
    const size_t at = s.empty() ? 0 : rng() % (s.size() + 1);
    switch (rng() % 7) {
      case 0: if (!s.empty() && at < s.size()) s[at] = kAlpha[rng() % (sizeof(kAlpha) - 1)]; break;
      case 1: s.insert(at, 1, kAlpha[rng() % (sizeof(kAlpha) - 1)]); break;
      case 2: if (at < s.size()) s.erase(at, 1 + rng() % 4); break;
      case 3: s.resize(at); break;
      case 4: if (at < s.size()) s.insert(at, s.substr(at, 1 + rng() % 12)); break;
      case 5: s.insert(at, rng() % 2 ? "FFFFFFFFF" : "\r\n"); break;
      default: if (at < s.size()) s[at] = (char)(rng() & 0xff); break;
    }
  }
  return s;
}

const char* kSeeds[] = {
    "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n",
    "3;e=1\r\nabc\r\n10\r\n0123456789ABCDEF\r\n0;f\r\nT: v\r\nU: w\r\n\r\n",
    "0\r\n\r\n",
    "a ;x=\"y\"\r\n0123456789\r\n0\r\n\r\n",
    "1\r\n{\r\n2\r\n\"a\r\n1\r\n}\r\n0\r\n\r\n",
};
}  // namespace

TEST(chunk_fuzz_seeds_hold) {
  for (const char* s : kSeeds)
    for (int lim : {0, 3, 16, 199, 255}) {
      std::string in(1, (char)lim);
      in += s;
      CHECK(chunkFuzzOne((const uint8_t*)in.data(), in.size()));
    }
  // The reference itself: the seeds are complete under a generous limit.
  CHECK(refDecode(kSeeds[0], 1000).done);
  CHECK_EQ(refDecode(kSeeds[0], 1000).out, std::string("hello world"));
}

TEST(chunk_fuzz_differential_mutants) {
  std::mt19937 rng(0xC0FFEEu);
  int bad = 0, done = 0;
  for (int i = 0; i < 40000; i++) {
    std::string in(1, (char)(rng() & 0xff));
    in += mutate(kSeeds[rng() % (sizeof(kSeeds) / sizeof(kSeeds[0]))], rng);
    if (!chunkFuzzOne((const uint8_t*)in.data(), in.size())) {
      if (bad++ < 5) {
        std::string hex;
        for (unsigned char c : in) { char b[4]; snprintf(b, sizeof b, "%02x", c); hex += b; }
        minitest::fail(__FILE__, __LINE__, "mismatch on " + hex);
      }
    }
    const Ref r = refDecode(in.substr(1), (unsigned char)in[0] < 200 ? (unsigned char)in[0]
                                                                   : AR_FEED_BODY_MAX_BYTES);
    done += r.done;
  }
  CHECK_EQ(bad, 0);
  CHECK(done > 1000);     // the mutants are not all broken: complete bodies are compared too
}
#endif
