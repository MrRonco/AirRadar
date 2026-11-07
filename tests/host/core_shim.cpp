// core_shim.cpp — the two platform symbols core/*.cpp needs on the host, for
// the run_core binary (Makefile). Everything else comes from desktop/shim, the
// same shim the UI harness uses, so the tests and the harness cannot drift.
// The clock is the test's to set: eviction is decided by track age, and a
// real clock would make the age ties that matter (rule 27) unreproducible.
#include <Arduino.h>
#include <stdarg.h>
#include "core_shim.h"

SerialShim Serial;
int SerialShim::printf(const char* f, ...) {
  va_list a;
  va_start(a, f);
  const int r = vprintf(f, a);
  va_end(a);
  return r;
}

uint32_t g_hostMs = 1000;
extern "C" uint32_t millis(void) { return g_hostMs; }
