// fuzz_tile.cpp — coverage-guided fuzzer for the JPEG tile path, no libFuzzer.
//
// Apple clang ships no libFuzzer runtime, so this is a small driver of our
// own around the same oracle libFuzzer would call (LLVMFuzzerTestOneInput in
// test_tile_fuzz.cpp: tileDecodeJpeg into a canaried mosaic, then the bare
// decoder with no validator). Adopted from the v7.3.0 security review's
// scratch fuzzer, which ran ~5.8 M executions against this code.
//
// Built by `make -C tests/host fuzz-tile` (see that target): the code under
// test with -fsanitize-coverage=trace-pc-guard, ASan and UBSan, and the
// decoder with AR_JD_REDZONES so ASan also sees an overrun between two
// allocations inside the decoder's pool. This file is built without the
// coverage flag, so the driver's own branches are not "coverage".
//
// Corpus: every file in -corpus DIR, or the synthetic seeds below
// (jpeg_builder.h, nothing fetched) when DIR is empty or not given. Inputs that reach a new edge are added to the
// in-memory corpus and, with -corpus, written back to DIR, so a later run
// (or libFuzzer, which reads the same layout) starts from them.
//
//   fuzz_tile [-seed N] [-secs S] [-corpus DIR] [-write-seeds DIR]
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <random>
#include <string>
#include <vector>
#include "jpeg_builder.h"

using jpegb::Bytes;
using jpegb::JpegSpec;
using jpegb::jpegBuild;
using jpegb::seg;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace {
const uint32_t kMaxGuards = 1u << 20;
const size_t   kMaxInput = 20000;           // mutants are capped here
uint8_t  g_hit[kMaxGuards], g_seen[kMaxGuards];
uint32_t g_guards = 0, g_seenCount = 0;
}  // namespace

// SanitizerCoverage's trace-pc-guard callbacks: number every edge once,
// then mark each one an input reaches.
extern "C" void __sanitizer_cov_trace_pc_guard_init(uint32_t* start, uint32_t* stop) {
  if (start == stop || *start) return;
  for (uint32_t* g = start; g < stop && g_guards + 1 < kMaxGuards; g++) *g = ++g_guards;
}
extern "C" void __sanitizer_cov_trace_pc_guard(uint32_t* guard) { g_hit[*guard] = 1; }

namespace {
std::mt19937_64 g_rng;
uint32_t pick(uint32_t n) { return n ? (uint32_t)(g_rng() % n) : 0; }

// Runs one input; true when it reached an edge no earlier input had.
bool runOne(const Bytes& b) {
  memset(g_hit, 0, g_guards + 1);
  LLVMFuzzerTestOneInput(b.data(), b.size());     // aborts on a slot escape
  bool fresh = false;
  for (uint32_t i = 1; i <= g_guards; i++) {
    if (g_hit[i] && !g_seen[i]) {
      g_seen[i] = 1;
      g_seenCount++;
      fresh = true;
    }
  }
  return fresh;
}

// Where the entropy-coded data starts (after the SOS header), or the middle
// when the walk cannot tell: mutating scan bytes while the header survives
// is what reaches the decoder rather than jpeg_check.
size_t scanStart(const Bytes& b) {
  size_t p = 2;
  while (p + 4 <= b.size() && b[p] == 0xFF) {
    const size_t len = ((size_t)b[p + 2] << 8) | b[p + 3];
    if (b[p + 1] == 0xDA) return p + 2 + len;
    p += 2 + len;
  }
  return b.size() / 2;
}

const uint8_t kInteresting[] = {0,    1,    2,    0x7f, 0x80, 0xfe, 0xff, 0xd0, 0xd7, 0xd9, 0xda,
                                0xc0, 0xc4, 0xdb, 0xdd, 0x11, 0x21, 0x22, 0x3f, 0x40, 0x41};
uint8_t interesting() { return kInteresting[pick(sizeof(kInteresting))]; }

// A segment length field at or after `at`, nudged or replaced.
void mutateLength(Bytes& b, size_t at) {
  for (size_t p = at; p + 3 < b.size(); p++) {
    if (b[p] == 0xFF && b[p + 1] != 0 && b[p + 1] != 0xFF && b[p + 1] < 0xD0) {
      const uint16_t old = (uint16_t)((b[p + 2] << 8) | b[p + 3]);
      const uint16_t v = pick(3) == 0 ? (uint16_t)g_rng() : (uint16_t)(old + (int)pick(5) - 2);
      b[p + 2] = (uint8_t)(v >> 8);
      b[p + 3] = (uint8_t)v;
      return;
    }
  }
}

// Replace the scan with random, mostly correctly stuffed, bytes.
void randomScan(Bytes& b, size_t ss) {
  if (ss > b.size()) return;
  b.resize(ss);
  const size_t n = 1 + pick(2000);
  for (size_t i = 0; i < n; i++) {
    const uint8_t c = pick(3) == 0 ? 0xFF : (uint8_t)g_rng();
    b.push_back(c);
    if (c == 0xFF && pick(4) != 0) b.push_back(0);
  }
  b.push_back(0xFF);
  b.push_back(0xD9);
}

void mutateOnce(Bytes& b, const std::vector<Bytes>& corpus) {
  if (b.empty()) b = {0xFF, 0xD8};
  const size_t ss = scanStart(b) > b.size() ? b.size() : scanStart(b);
  const bool inScan = pick(2) && ss < b.size();
  const size_t at = inScan ? ss + pick((uint32_t)(b.size() - ss)) : pick((uint32_t)b.size());
  const Bytes& other = corpus[pick((uint32_t)corpus.size())];
  switch (pick(13)) {
    case 0: b[at] ^= (uint8_t)(1u << pick(8)); break;
    case 1: b[at] = (uint8_t)g_rng(); break;
    case 2: b[at] = interesting(); break;
    case 3: if (pick(4) == 0) b.resize(at); break;
    case 4: b.insert(b.begin() + (long)at, interesting()); break;
    case 5: if (b.size() > 1) b.erase(b.begin() + (long)at); break;
    case 6: {                                     // duplicate a slice
      const size_t n = 1 + pick(32);
      if (at + n <= b.size())
        b.insert(b.begin() + (long)pick((uint32_t)b.size()), b.begin() + (long)at,
                 b.begin() + (long)(at + n));
      break;
    }
    case 7: mutateLength(b, at); break;
    case 8: randomScan(b, ss); break;
    case 9: {                                     // a slice of another input
      const size_t a = pick((uint32_t)other.size()), n = 1 + pick(64);
      if (a + n <= other.size())
        b.insert(b.begin() + (long)pick((uint32_t)b.size()), other.begin() + (long)a,
                 other.begin() + (long)(a + n));
      break;
    }
    case 10: {                                    // this header, another's scan
      const size_t os = scanStart(other);
      if (os <= other.size()) {
        Bytes nb(b.begin(), b.begin() + (long)ss);
        nb.insert(nb.end(), other.begin() + (long)os, other.end());
        b = nb;
      }
      break;
    }
    case 11:                                      // nudge a DQT/DHT byte
      if (ss > 20) { const size_t p = pick((uint32_t)ss); b[p] = (uint8_t)(b[p] + (int)pick(5) - 2); }
      break;
    default: {                                    // a run of one byte
      const uint8_t c = pick(2) ? 0x00 : (uint8_t)g_rng();
      for (size_t i = 0, n = 1 + pick(300); i < n && at + i < b.size(); i++) b[at + i] = c;
    }
  }
}

Bytes mutate(Bytes b, const std::vector<Bytes>& corpus) {
  for (int k = 0, ops = 1 + (int)pick(5); k < ops; k++) mutateOnce(b, corpus);
  if (b.size() > kMaxInput) b.resize(kMaxInput);
  return b;
}

uint8_t randomSymbol(bool ac) {
  if (!ac) return (uint8_t)pick(12);
  const int run = (int)pick(16), size = (int)pick(11);
  if (size == 0) return pick(2) ? 0x00 : 0xF0;
  return (uint8_t)((run << 4) | size);
}

// A random prefix code that respects Kraft's inequality, as a DHT body.
Bytes randomHuffman(bool ac, uint8_t tcth) {
  uint8_t bits[16] = {0};
  const unsigned maxSym = ac ? 162 : 12, want = 1 + pick(maxSym);
  unsigned total = 0, code = 0;
  for (int len = 1; len <= 16; len++) {
    const unsigned room = (1u << len) - code;
    unsigned c = 0;
    if (pick(3) == 0 || len >= 4) {
      c = pick(room + 1);
      if (c > want - total) c = want - total;
      if (c > 255) c = 255;
    }
    if (total == 0 && len == 16 && c == 0) c = 1;
    bits[len - 1] = (uint8_t)c;
    total += c;
    code = (code + c) << 1;
  }
  if (total == 0) { bits[1] = 1; total = 1; }
  Bytes d = {tcth};
  d.insert(d.end(), bits, bits + 16);
  for (unsigned i = 0; i < total; i++) d.push_back(randomSymbol(ac));
  return d;
}

// A structurally plausible baseline JPEG: random quantisers, sampling,
// tables, restart interval and stuffed scan data.
Bytes generate() {
  Bytes b = {0xFF, 0xD8};
  const int comps = pick(4) == 0 ? 1 : 3;
  static const uint8_t kSamp[3] = {0x11, 0x21, 0x22};
  const uint8_t ys = comps == 1 ? 0x11 : kSamp[pick(3)];
  const int nq = comps == 3 ? 2 : 1;
  for (int id = 0; id < nq; id++) {
    Bytes q(65);
    q[0] = (uint8_t)id;
    for (int i = 1; i < 65; i++) q[i] = pick(4) == 0 ? 255 : (pick(6) == 0 ? 0 : (uint8_t)(1 + pick(60)));
    seg(b, 0xDB, q);
  }
  Bytes sof = {8, 1, 0, 1, 0, (uint8_t)comps};
  for (int c = 0; c < comps; c++) {
    sof.push_back((uint8_t)(c + 1));
    sof.push_back(c == 0 ? ys : 0x11);
    sof.push_back(c == 0 ? 0 : (uint8_t)(nq - 1));
  }
  seg(b, 0xC0, sof);
  seg(b, 0xC4, randomHuffman(false, 0x00));
  seg(b, 0xC4, randomHuffman(true, 0x10));
  if (comps == 3) {
    seg(b, 0xC4, randomHuffman(false, 0x01));
    seg(b, 0xC4, randomHuffman(true, 0x11));
  }
  const int dri = pick(3) == 0 ? 1 + (int)pick(40) : 0;
  if (dri) seg(b, 0xDD, Bytes{(uint8_t)(dri >> 8), (uint8_t)dri});
  Bytes sos = {(uint8_t)comps};
  for (int c = 0; c < comps; c++) {
    sos.push_back((uint8_t)(c + 1));
    sos.push_back(c == 0 ? 0x00 : 0x11);
  }
  sos.insert(sos.end(), {0, 63, 0});
  seg(b, 0xDA, sos);
  const size_t n = pick(3) == 0 ? 1 + pick(70000) : 1 + pick(3000);
  for (size_t i = 0; i < n; i++) {
    const uint32_t k = pick(8);
    const uint8_t c = k == 0 ? 0xFF : k == 1 ? 0x00 : k == 2 ? (uint8_t)(g_rng() | 0xF0) : (uint8_t)g_rng();
    b.push_back(c);
    if (c == 0xFF) b.push_back(0x00);
    if (dri && pick(300) == 0) { b.push_back(0xFF); b.push_back((uint8_t)(0xD0 + pick(8))); }
  }
  b.push_back(0xFF);
  b.push_back(0xD9);
  return b;
}

// The synthetic seed corpus: every sampling, with and without restarts and
// texture, grey, the patch-1 overflow and the patch-8 extreme coefficients.
std::vector<Bytes> seeds() {
  std::vector<Bytes> v;
  int y = 60;
  for (uint8_t sy : {(uint8_t)0x11, (uint8_t)0x21, (uint8_t)0x22})
    for (int dri : {0, 3, 16})
      for (bool tex : {false, true}) {
        JpegSpec s;
        s.ySamp = sy;
        s.dri = dri;
        s.texture = tex;
        s.y = (y += 23) % 200 + 20;
        v.push_back(jpegBuild(s));
      }
  JpegSpec g;
  g.comps = 1;
  g.texture = true;
  v.push_back(jpegBuild(g));
  JpegSpec o;
  o.acOverflow = true;
  v.push_back(jpegBuild(o));
  JpegSpec e;
  e.qval = 255;
  e.yAc = {{1, 1023}, {2, -1023}, {5, 900}, {9, 700}};
  v.push_back(jpegBuild(e));
  JpegSpec e2;
  e2.ySamp = 0x22;
  e2.qval = 200;
  for (int z = 1; z <= 63; z++) e2.yAc.push_back({z, (z & 1) ? 1000 : -1000});
  e2.yAcBlocks = 20;
  v.push_back(jpegBuild(e2));
  return v;
}

bool readFile(const std::string& path, Bytes& out) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  out.clear();
  uint8_t buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < kMaxInput) out.insert(out.end(), buf, buf + n);
  fclose(f);
  if (out.size() > kMaxInput) out.resize(kMaxInput);
  return true;
}

bool writeFile(const std::string& path, const Bytes& b) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  const bool ok = fwrite(b.data(), 1, b.size(), f) == b.size();
  return fclose(f) == 0 && ok;
}

size_t loadDir(const std::string& dir, std::vector<Bytes>& corpus) {
  DIR* d = opendir(dir.c_str());
  if (!d) return 0;
  size_t n = 0;
  Bytes b;
  for (dirent* e; (e = readdir(d)) != nullptr;) {
    if (e->d_name[0] == '.') continue;
    if (readFile(dir + "/" + e->d_name, b) && !b.empty()) { corpus.push_back(b); n++; }
  }
  closedir(d);
  return n;
}

int writeSeeds(const std::string& dir) {
  const std::vector<Bytes> s = seeds();
  for (size_t i = 0; i < s.size(); i++) {
    char name[32];
    snprintf(name, sizeof(name), "/seed-%02zu.jpg", i);
    if (!writeFile(dir + name, s[i])) {
      fprintf(stderr, "fuzz_tile: cannot write %s%s\n", dir.c_str(), name);
      return 1;
    }
  }
  printf("fuzz_tile: %zu synthetic seeds in %s\n", s.size(), dir.c_str());
  return 0;
}

struct Args {
  uint64_t    seed = 1;
  int         secs = 60;
  std::string corpus, writeSeedsTo;
};

bool parseArgs(int argc, char** argv, Args& a) {
  for (int i = 1; i < argc; i++) {
    const std::string k = argv[i];
    if (i + 1 >= argc) return false;
    const char* v = argv[++i];
    if (k == "-seed") a.seed = strtoull(v, nullptr, 10);
    else if (k == "-secs") a.secs = atoi(v);
    else if (k == "-corpus") a.corpus = v;
    else if (k == "-write-seeds") a.writeSeedsTo = v;
    else return false;
  }
  return a.secs > 0;
}
}  // namespace

int main(int argc, char** argv) {
  Args a;
  if (!parseArgs(argc, argv, a)) {
    fprintf(stderr, "usage: fuzz_tile [-seed N] [-secs S] [-corpus DIR] [-write-seeds DIR]\n");
    return 2;
  }
  if (!a.writeSeedsTo.empty()) return writeSeeds(a.writeSeedsTo);
  g_rng.seed(a.seed);
  // The corpus directory, or the built-in seeds when there is none (or it is
  // empty): `make fuzz-tile` writes the seeds there first, so each is run once.
  std::vector<Bytes> corpus;
  const size_t loaded = a.corpus.empty() ? 0 : loadDir(a.corpus, corpus);
  if (corpus.empty()) corpus = seeds();
  for (const Bytes& c : corpus) runOne(c);
  const size_t initial = corpus.size();
  const time_t t0 = time(nullptr);
  uint64_t iters = 0;
  size_t written = 0;
  while (time(nullptr) - t0 < a.secs) {
    iters++;
    const Bytes m = pick(10) < 4 ? generate() : mutate(corpus[pick((uint32_t)corpus.size())], corpus);
    if (!runOne(m)) continue;
    corpus.push_back(m);
    if (a.corpus.empty()) continue;
    char name[64];
    snprintf(name, sizeof(name), "/cov-%llu-%06zu.jpg", (unsigned long long)a.seed, corpus.size());
    written += writeFile(a.corpus + name, m);
  }
  printf("fuzz_tile: seed %llu, %d s, %llu execs, corpus %zu -> %zu (%zu loaded, %zu written), "
         "edges %u of %u, 0 findings\n",
         (unsigned long long)a.seed, a.secs, (unsigned long long)iters, initial, corpus.size(),
         loaded, written, g_seenCount, g_guards);
  return 0;
}
