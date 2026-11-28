// Runs every TEST() linked into the binary. Exit status is the gate.
#include "minitest.h"

int main() {
  int n = 0;
  for (minitest::Case* c = minitest::head(); c; c = c->next, ++n) {
    const int before = minitest::failures();
    c->fn();
    std::printf("%s %s\n", minitest::failures() == before ? "ok  " : "FAIL", c->name);
  }
  std::printf("%d tests, %d failed checks\n", n, minitest::failures());
  return minitest::failures() ? 1 : 0;
}
