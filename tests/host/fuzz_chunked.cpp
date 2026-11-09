// fuzz_chunked.cpp — coverage-guided fuzzer for logic/http_body's chunked
// decoder, no libFuzzer (Apple clang ships no runtime; see fuzz_tile.cpp,
// whose driver this follows). It calls the same LLVMFuzzerTestOneInput that
// libFuzzer would: the differential oracle in test_http_body_fuzz.cpp built
// with -DAR_LIBFUZZER, which aborts on any disagreement with the reference
// decoder or any broken invariant. ASan + UBSan; only the code under test
// carries -fsanitize-coverage=trace-pc-guard.
//
// Seeds are synthetic chunked bodies (below); every input that reaches a new
// edge joins the in-memory corpus and, with -corpus, is written to DIR, one
// file each (the layout libFuzzer reads). Byte 0 of an input picks the limit.
//
//   fuzz_chunked [-seed N] [-secs S] [-corpus DIR]
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <random>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace {
typedef std::vector<uint8_t> Bytes;
const uint32_t kMaxGuards = 1u << 18;
const size_t   kMaxInput = 8192;
uint8_t  g_hit[kMaxGuards], g_seen[kMaxGuards];
uint32_t g_guards = 0, g_seenCount = 0;
}  // namespace

extern "C" void __sanitizer_cov_trace_pc_guard_init(uint32_t* start, uint32_t* stop) {
  if (start == stop || *start) return;
  for (uint32_t* g = start; g < stop && g_guards + 1 < kMaxGuards; g++) *g = ++g_guards;
}
extern "C" void __sanitizer_cov_trace_pc_guard(uint32_t* guard) { g_hit[*guard] = 1; }

namespace {
std::mt19937_64 g_rng;
uint32_t pick(uint32_t n) { return n ? (uint32_t)(g_rng() % n) : 0; }

bool runOne(const Bytes& b) {
  memset(g_hit, 0, g_guards + 1);
  LLVMFuzzerTestOneInput(b.data(), b.size());       // aborts on a finding
  bool fresh = false;
  for (uint32_t i = 1; i <= g_guards; i++)
    if (g_hit[i] && !g_seen[i]) { g_seen[i] = 1; g_seenCount++; fresh = true; }
  return fresh;
}

// Framing-aware tokens: what the decoder's states branch on.
const char* kTokens[] = {"\r\n", "\r", "\n", ";", " ", "\t", "0", "FFFFFFFF", "100000000",
                         "7fffffff", "400000", "400001", ";a=\"b\"", "0\r\n\r\n", "X: y\r\n",
                         "\x7f", "\x01", "\x80", "\"", "=", "g"};

Bytes mutate(Bytes b, const std::vector<Bytes>& corpus) {
  for (int k = 0, ops = 1 + (int)pick(5); k < ops; k++) {
    const size_t at = pick((uint32_t)b.size() + 1);
    switch (pick(8)) {
      case 0: if (at < b.size()) b[at] = (uint8_t)g_rng(); break;
      case 1: if (at < b.size()) b.erase(b.begin() + at, b.begin() + std::min(b.size(), at + 1 + pick(8))); break;
      case 2: { const char* t = kTokens[pick(sizeof(kTokens) / sizeof(kTokens[0]))];
                b.insert(b.begin() + at, t, t + strlen(t)); break; }
      case 3: if (at < b.size()) { const size_t n = 1 + pick(16);
                Bytes r(b.begin() + at, b.begin() + std::min(b.size(), at + n));
                b.insert(b.begin() + at, r.begin(), r.end()); } break;
      case 4: b.resize(at); break;
      case 5: { const Bytes& o = corpus[pick((uint32_t)corpus.size())];
                const size_t from = pick((uint32_t)o.size() + 1);
                b.insert(b.begin() + at, o.begin() + from, o.end()); break; }
      case 6: if (!b.empty()) b[0] = (uint8_t)g_rng(); break;          // the limit
      default: b.insert(b.begin() + at, (uint8_t)pick(256)); break;
    }
  }
  if (b.size() > kMaxInput) b.resize(kMaxInput);
  return b;
}

Bytes seed(uint8_t limitByte, const char* body) {
  Bytes b(1, limitByte);
  b.insert(b.end(), body, body + strlen(body));
  return b;
}

std::vector<Bytes> seeds() {
  return {seed(255, "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n"),
          seed(255, "3;e=1\r\nabc\r\n10\r\n0123456789ABCDEF\r\n0;f\r\nT: v\r\n\r\n"),
          seed(16, "6\r\nabcdef\r\na\r\n0123456789\r\n0\r\n\r\n"),
          seed(255, "a \t;x=\"y z\"\r\n0123456789\r\n0\r\nA: b\r\nC: d\r\n\r\n"),
          seed(0, "0\r\n\r\n")};
}

void writeFile(const std::string& path, const Bytes& b) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return;
  fwrite(b.data(), 1, b.size(), f);
  fclose(f);
}

size_t loadDir(const std::string& dir, std::vector<Bytes>& corpus) {
  DIR* d = opendir(dir.c_str());
  if (!d) return 0;
  size_t n = 0;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    FILE* f = fopen((dir + "/" + e->d_name).c_str(), "rb");
    if (!f) continue;
    Bytes b(kMaxInput);
    b.resize(fread(b.data(), 1, b.size(), f));
    fclose(f);
    if (!b.empty()) { corpus.push_back(b); n++; }
  }
  closedir(d);
  return n;
}
}  // namespace

int main(int argc, char** argv) {
  unsigned long long seedN = 1;
  int secs = 60;
  std::string dir;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-seed")) seedN = strtoull(argv[i + 1], nullptr, 10);
    else if (!strcmp(argv[i], "-secs")) secs = atoi(argv[i + 1]);
    else if (!strcmp(argv[i], "-corpus")) dir = argv[i + 1];
    else { fprintf(stderr, "usage: fuzz_chunked [-seed N] [-secs S] [-corpus DIR]\n"); return 2; }
  }
  g_rng.seed(seedN);
  std::vector<Bytes> corpus;
  const size_t loaded = dir.empty() ? 0 : loadDir(dir, corpus);
  for (const Bytes& s : seeds()) corpus.push_back(s);
  for (const Bytes& c : corpus) runOne(c);
  const size_t initial = corpus.size();
  const time_t end = time(nullptr) + secs;
  unsigned long long iters = 0;
  size_t written = 0;
  while (time(nullptr) < end) {
    for (int k = 0; k < 1000; k++, iters++) {
      const Bytes m = mutate(corpus[pick((uint32_t)corpus.size())], corpus);
      if (!runOne(m)) continue;
      corpus.push_back(m);
      if (dir.empty()) continue;
      char name[64];
      snprintf(name, sizeof(name), "/cov-%llu-%06zu.bin", seedN, corpus.size());
      writeFile(dir + name, m);
      written++;
    }
  }
  printf("fuzz_chunked: seed %llu, %d s, %llu execs, corpus %zu -> %zu (%zu loaded, %zu written), "
         "%u of %u edges, 0 findings\n", seedN, secs, iters, initial, corpus.size(), loaded,
         written, g_seenCount, g_guards);
  return 0;
}
