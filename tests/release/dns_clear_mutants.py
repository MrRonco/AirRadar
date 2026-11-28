# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Source mutants of rule 42's glue, for tests/release/test_dns_clear_locked.sh.

Each mutant is one or more exact text substitutions in the sketch copy. Every
one of them builds, and every one must make tests/release/dns-clear-locked.sh
FAIL on the linked image. An anchor that is no longer in the source stops the
harness with an error rather than skipping the mutant, so the list cannot rot
silently when dns_lock.cpp changes.

  python3 dns_clear_mutants.py list
  python3 dns_clear_mutants.py apply NAME SKETCH_DIR

Where each came from: R2 = the builder's round-2 run, SEC/CODE = the
security and code reviewers' re-checks, R3 = added with the round-3 checker
for the classes it newly claims.
"""
import sys

DNS = "src/net/dns_lock.cpp"
TAKE = "void ar_core_lock_take(void) { LOCK_TCPIP_CORE(); }"
GIVE = "void ar_core_lock_give(void) { UNLOCK_TCPIP_CORE(); }"
HOLDS = "bool ar_core_lock_caller_holds(void) { return sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER); }"
UP = "return sys_thread_tcpip(LWIP_CORE_IS_TCPIP_INITIALIZED);"
RUN = "  coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare);\n"
TABLE = "{ar_core_lock_stack_up, ar_core_lock_caller_holds,"
GAI_BODY = "  s_lookupsInFlight.fetch_add(1);\n  const int err = lwip_getaddrinfo(nodename, servname, hints, res);\n"

MUTANTS = {
    # --- the four port functions ---------------------------------------------
    "take-noop (R2, CODE)":            [(DNS, TAKE, "void ar_core_lock_take(void) { }")],
    "take-mutex-only (R2)":            [(DNS, TAKE, "void ar_core_lock_take(void) { sys_mutex_lock(&lock_tcpip_core); }")],
    "take-mark-only (SEC)":            [(DNS, TAKE, "void ar_core_lock_take(void) { sys_thread_tcpip(LWIP_CORE_LOCK_MARK_HOLDER); }")],
    "take-is-unlock (CODE)":           [(DNS, TAKE, "void ar_core_lock_take(void) { UNLOCK_TCPIP_CORE(); }")],
    "take-alternate-calls (SEC)":      [(DNS, TAKE, "void ar_core_lock_take(void) { static uint32_t n; if ((++n) & 1) LOCK_TCPIP_CORE(); }")],
    "take-early-retw (CODE R3-1)":     [(DNS, TAKE, "void ar_core_lock_take(void) { __asm__ volatile(\"retw\"); LOCK_TCPIP_CORE(); }")],
    "give-swapped (SEC)":              [(DNS, GIVE, "void ar_core_lock_give(void) { sys_mutex_unlock(&lock_tcpip_core); "
                                                    "sys_thread_tcpip(LWIP_CORE_LOCK_UNMARK_HOLDER); }")],
    "give-alternate-calls (R3)":       [(DNS, GIVE, "void ar_core_lock_give(void) { static uint32_t n; if ((++n) & 1) UNLOCK_TCPIP_CORE(); }")],
    "holds-negated (R2)":              [(DNS, HOLDS, "bool ar_core_lock_caller_holds(void) { return !sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER); }")],
    "holds-discarded (SEC)":           [(DNS, HOLDS, "bool ar_core_lock_caller_holds(void) { (void)sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER); return true; }")],
    "stack-up-asks-holder (R2)":       [(DNS, UP, "return sys_thread_tcpip(LWIP_CORE_LOCK_QUERY_HOLDER);")],
    "ops-swapped (R2)":                [(DNS, TABLE, "{ar_core_lock_caller_holds, ar_core_lock_stack_up,")],
    # --- the wrapper -----------------------------------------------------------
    "wrapper-bare-direct (R2, CODE)":  [(DNS, RUN, "  ar_dns_clear_cache_bare();\n" + RUN)],
    "wrapper-clear-direct (R2, CODE)": [(DNS, RUN, "  dns_clear_cache();\n" + RUN)],
    "wrapper-else-bare (SEC)":         [(DNS, RUN, "  { static uint32_t k; if ((++k) % 3) coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare);\n"
                                                   "    else ar_dns_clear_cache_bare(); }\n")],
    # --- anything else in the image reaching the clear ------------------------
    "elsewhere-calls-bare (R3)":       [(DNS, GAI_BODY, "  s_lookupsInFlight.fetch_add(1);\n  if (!nodename) ar_dns_clear_cache_bare();\n"
                                                        "  const int err = lwip_getaddrinfo(nodename, servname, hints, res);\n")],
    "elsewhere-pointer-to-bare (R3)":  [(DNS, GAI_BODY, "  s_lookupsInFlight.fetch_add(1);\n  if (!nodename) ar_mut_hook();\n"
                                                        "  const int err = lwip_getaddrinfo(nodename, servname, hints, res);\n"),
                                        (DNS, "static std::atomic<uint32_t> s_lookupsInFlight{0};\n",
                                              "static std::atomic<uint32_t> s_lookupsInFlight{0};\n"
                                              "extern \"C\" void (*volatile ar_mut_hook)(void);\n"
                                              "void (*volatile ar_mut_hook)(void) = ar_dns_clear_cache_bare;\n")],
    "elsewhere-asm-call8-clear (CODE)": [(DNS, GAI_BODY, "  s_lookupsInFlight.fetch_add(1);\n"
                                                         "  if (!nodename) __asm__ volatile(\"call8 dns_clear_cache\" ::: \"memory\");\n"
                                                         "  const int err = lwip_getaddrinfo(nodename, servname, hints, res);\n")],
}


def apply(name, sketch):
    for rel, old, new in MUTANTS[name]:
        path = f"{sketch}/{rel}"
        text = open(path).read()
        if text.count(old) != 1:
            sys.exit(f"mutant '{name}': its anchor is not exactly once in {rel}; update the mutant")
        open(path, "w").write(text.replace(old, new))


if __name__ == "__main__":
    if sys.argv[1:2] == ["list"]:
        print("\n".join(MUTANTS))
    elif sys.argv[1:2] == ["apply"] and len(sys.argv) == 4:
        apply(sys.argv[2], sys.argv[3])
    else:
        sys.exit(__doc__)
