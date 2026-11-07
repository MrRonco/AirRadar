// minitest.h — the host test runner for the logic layer (CLAUDE.md "Testing and
// review", rule 2). Header-only, no dependencies: TEST() registers a function,
// CHECK()/CHECK_EQ() record failures without stopping the test, and main()
// (tests/host/main.cpp) runs everything and exits non-zero on any failure.
#pragma once
#include <cstdio>
#include <cstring>
#include <string>

namespace minitest {
struct Case { const char* name; void (*fn)(); Case* next; };
inline Case*& head() { static Case* h = nullptr; return h; }
inline int& failures() { static int f = 0; return f; }
struct Reg { Reg(Case* c) { c->next = head(); head() = c; } };
inline void fail(const char* file, int line, const std::string& what) {
  ++failures();
  std::fprintf(stderr, "  FAIL %s:%d: %s\n", file, line, what.c_str());
}
inline std::string show(const char* s) { return s ? std::string("\"") + s + "\"" : "null"; }
inline std::string show(const std::string& s) { return "\"" + s + "\""; }
inline std::string show(bool v) { return v ? "true" : "false"; }
template <typename T> std::string show(const T& v) { return std::to_string(v); }
inline bool eq(const char* a, const char* b) { return a && b ? std::strcmp(a, b) == 0 : a == b; }
template <typename A, typename B> bool eq(const A& a, const B& b) { return a == b; }
}  // namespace minitest

#define MT_CAT2(a, b) a##b
#define MT_CAT(a, b) MT_CAT2(a, b)
#define TEST(name)                                                        \
  static void name();                                                     \
  static minitest::Case MT_CAT(mt_case_, name) = {#name, name, nullptr};  \
  static minitest::Reg MT_CAT(mt_reg_, name)(&MT_CAT(mt_case_, name));    \
  static void name()
#define CHECK(cond) \
  do { if (!(cond)) minitest::fail(__FILE__, __LINE__, "CHECK(" #cond ")"); } while (0)
#define CHECK_EQ(a, b)                                                       \
  do {                                                                       \
    auto&& mt_a = (a); auto&& mt_b = (b);                                    \
    if (!minitest::eq(mt_a, mt_b))                                           \
      minitest::fail(__FILE__, __LINE__, "CHECK_EQ(" #a ", " #b "): " +      \
                     minitest::show(mt_a) + " != " + minitest::show(mt_b));  \
  } while (0)
