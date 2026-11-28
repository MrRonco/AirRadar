// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// Rule 45 (v7.3.0 RC10): every network task's stack is internal RAM. RC9 put
// them in PSRAM; that saved 12.8 K a task and wiggled the whole screen on the
// cloud feed (HIL 33(b) and the blind A/B), so the change was reverted, not
// tuned. These tests read net/net_tasks.cpp, the only file allowed to create
// a network task (tools/policy-check.sh net-task-owner), because the create
// call is FreeRTOS glue that no host test can link: one create call, and it
// asks for MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT and nothing else -- no
// PSRAM, no "any memory" default, no second attempt with other caps. The
// release ELF is checked for the same thing (tests/release/net-task-flash.sh:
// the caps word netSpawn() actually passes). Run from tests/host.
#include "minitest.h"
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

const char* const kNetTasks = "../../firmware/AirRadar/src/net/net_tasks.cpp";

std::string slurp(const char* path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

// The source with comments removed and every string or character literal
// emptied, so a name in a comment or a log line never counts.
std::string codeOnly(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    if (s.compare(i, 2, "//") == 0) {
      while (i < s.size() && s[i] != '\n') i++;
    } else if (s.compare(i, 2, "/*") == 0) {
      const size_t e = s.find("*/", i + 2);
      i = e == std::string::npos ? s.size() : e + 2;
      out += ' ';
    } else if (s[i] == '"' || s[i] == '\'') {
      const char q = s[i++];
      while (i < s.size() && s[i] != q) i += s[i] == '\\' ? 2 : 1;
      i++;
      out += q;
      out += q;
    } else {
      out += s[i++];
    }
  }
  return out;
}

bool identChar(char c) { return isalnum((unsigned char)c) || c == '_'; }

// Every identifier in code that starts with `prefix`, with its offset.
std::vector<std::pair<size_t, std::string>> idents(const std::string& code, const std::string& prefix) {
  std::vector<std::pair<size_t, std::string>> out;
  for (size_t at = code.find(prefix); at != std::string::npos; at = code.find(prefix, at + 1)) {
    if (at > 0 && identChar(code[at - 1])) continue;
    size_t e = at;
    while (e < code.size() && identChar(code[e])) e++;
    out.emplace_back(at, code.substr(at, e - at));
  }
  return out;
}

// The top-level arguments of the call whose name starts at `at`, whitespace
// removed. Empty if no balanced argument list follows.
std::vector<std::string> callArgs(const std::string& code, size_t at) {
  size_t p = code.find('(', at);
  std::vector<std::string> args;
  if (p == std::string::npos) return args;
  int depth = 0;
  std::string cur;
  for (size_t i = p; i < code.size(); i++) {
    const char c = code[i];
    if (c == '(' || c == '[' || c == '{') {
      if (depth++ == 0) continue;
    } else if (c == ')' || c == ']' || c == '}') {
      if (--depth == 0) {
        args.push_back(cur);
        return args;
      }
    } else if (c == ',' && depth == 1) {
      args.push_back(cur);
      cur.clear();
      continue;
    }
    if (!isspace((unsigned char)c)) cur += c;
  }
  return {};
}

std::set<std::string> orTerms(const std::string& expr) {
  std::set<std::string> out;
  std::string cur;
  for (char c : expr + "|") {
    if (c == '|') {
      if (!cur.empty()) out.insert(cur);
      cur.clear();
    } else if (c != '(' && c != ')') {
      cur += c;
    }
  }
  return out;
}

}  // namespace

TEST(net_tasks_create_exactly_one_way) {
  const std::string code = codeOnly(slurp(kNetTasks));
  CHECK(code.size() > 1000);   // the real file was read
  const auto creates = idents(code, "xTaskCreate");
  // One create call: a second one (RC9's internal-stack fallback after a
  // failed PSRAM create) is a second set of caps to keep right.
  CHECK_EQ(creates.size(), (size_t)1);
  for (const auto& c : creates)
    if (c.second != "xTaskCreatePinnedToCoreWithCaps")
      minitest::fail(__FILE__, __LINE__, "net_tasks.cpp creates a task with " + c.second);
  // And it is deleted the matching way: by the reaper, never by itself.
  const auto deletes = idents(code, "vTaskDelete");
  CHECK_EQ(deletes.size(), (size_t)1);
  for (const auto& d : deletes)
    if (d.second != "vTaskDeleteWithCaps")
      minitest::fail(__FILE__, __LINE__, "net_tasks.cpp deletes a task with " + d.second);
}

TEST(net_tasks_stack_caps_are_internal_8bit_only) {
  const std::string code = codeOnly(slurp(kNetTasks));
  CHECK(code.size() > 1000);
  const std::set<std::string> want = {"MALLOC_CAP_INTERNAL", "MALLOC_CAP_8BIT"};
  int seen = 0;
  for (const auto& c : idents(code, "xTaskCreatePinnedToCoreWithCaps")) {
    const std::vector<std::string> a = callArgs(code, c.first);
    // entry, name, depth, arg, prio, handle, core, caps
    if (a.size() != 8) {
      minitest::fail(__FILE__, __LINE__,
                     "xTaskCreatePinnedToCoreWithCaps with " + std::to_string(a.size()) + " arguments");
      continue;
    }
    seen++;
    if (orTerms(a[7]) != want)
      minitest::fail(__FILE__, __LINE__, "stack caps are '" + a[7] +
                                             "', not MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT");
  }
  CHECK_EQ(seen, 1);
  // No other capability is named anywhere in the file's code: no SPIRAM, no
  // DEFAULT (which may be PSRAM), nothing a later edit could slip in.
  for (const auto& m : idents(code, "MALLOC_CAP_"))
    if (!want.count(m.second))
      minitest::fail(__FILE__, __LINE__, "net_tasks.cpp names " + m.second);
}

// The helpers themselves, so the two tests above cannot pass by reading
// nothing (rule 27: the probe must be able to come out wrong).
TEST(net_tasks_source_probe_sees_a_psram_create) {
  const std::string rc9 = codeOnly(
      "// xTaskCreate in a comment\n"
      "BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(e, \"x(,)\", 12288, a, 1, &h, 0,\n"
      "    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);\n"
      "if (ok != pdPASS) ok = xTaskCreatePinnedToCoreWithCaps(e, n, 12288, a, 1, &h, 0,\n"
      "    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);\n");
  const auto c = idents(rc9, "xTaskCreate");
  CHECK_EQ(c.size(), (size_t)2);
  const std::vector<std::string> a = callArgs(rc9, c[0].first);
  CHECK_EQ(a.size(), (size_t)8);
  CHECK_EQ(a[1], std::string("\"\""));   // the string's comma and parens are gone
  CHECK(orTerms(a[7]) == (std::set<std::string>{"MALLOC_CAP_SPIRAM", "MALLOC_CAP_8BIT"}));
  CHECK_EQ(idents(rc9, "MALLOC_CAP_").size(), (size_t)4);
  CHECK(codeOnly("/* MALLOC_CAP_SPIRAM */ x").find("MALLOC") == std::string::npos);
  CHECK(callArgs("f", 0).empty());
  CHECK(callArgs("f(a", 0).empty());
}

// RC10 review L-2 and L-3. The arithmetic is tested in test_spawn_heap.cpp;
// these hold the device glue to it, which no host test can link. The text
// of `body` from the first `{` after `name` to its matching `}`.
namespace {
std::string bodyOf(const std::string& code, const std::string& name) {
  const size_t at = code.find(name);
  if (at == std::string::npos) return "";
  const size_t open = code.find('{', at);
  if (open == std::string::npos) return "";
  int depth = 0;
  for (size_t i = open; i < code.size(); i++) {
    depth += code[i] == '{';
    depth -= code[i] == '}';
    if (depth == 0) return code.substr(open, i - open + 1);
  }
  return "";
}
const char* const kState = "../../firmware/AirRadar/src/core/state.cpp";
const char* const kEnrich = "../../firmware/AirRadar/src/net/enrich.cpp";
}  // namespace

// L-2: the loop-side gate counts the task it is about to create.
TEST(net_spawn_gate_counts_the_task_stack) {
  const std::string code = codeOnly(slurp(kState));
  CHECK(code.size() > 1000);
  const std::string gate = bodyOf(code, "bool tlsGateOpen()");
  CHECK(gate.find("netSpawnHeapOk()") != std::string::npos);
  CHECK(gate.find("tlsHeapOk()") == std::string::npos);   // not the task-side test
  const std::string heap = bodyOf(code, "bool netSpawnHeapOk()");
  CHECK(heap.find("tlsSpawnHeapOk(") != std::string::npos);
  CHECK(heap.find("AR_NET_TASK_INTERNAL_B") != std::string::npos);
  // Round 2, R2-L2: every verdict, the ISS's included, goes through the
  // episode counter, and the function returns what it noted.
  CHECK(heap.find("heapShutNote(") != std::string::npos);
  CHECK(heap.find("millis()") != std::string::npos);
}

// L-3: the ISS, which passes no TLS gate, checks the heap before its spawn.
TEST(net_spawn_iss_checks_the_heap_first) {
  const std::string code = codeOnly(slurp(kEnrich));
  const size_t ask = code.find("netSpawnAllowed(NK_ISS)");
  const size_t spawn = code.find("netSpawn(NK_ISS");
  CHECK(ask != std::string::npos && spawn != std::string::npos && ask < spawn);
  if (ask == std::string::npos || spawn == std::string::npos || ask > spawn) return;
  const std::string between = code.substr(ask, spawn - ask);
  CHECK(between.find("netSpawnHeapOk()") != std::string::npos);
  CHECK_EQ(code.find("netSpawn(NK_ISS", spawn + 1), std::string::npos);   // one ISS spawn
  CHECK(bodyOf("f() { a { b } c } d", "f()") == "{ a { b } c }");
  CHECK(bodyOf("f() { a", "f()").empty());
}
