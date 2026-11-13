# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Rule 42 on the linked image: read by tests/release/dns-clear-locked.sh.

Input: the objdump -d text of the image (property tables removed, so every
symbol's range decodes as code), `nm` output, and the ELF itself (for the
four words of the ar_core_lock_ops table). Each function is reduced to the calls it makes, with
the value its first two argument registers (a10, a11) held at the call, by
following movi, mov and l32r within the function. That is enough for the glue
in net/dns_lock.cpp, which is straight-line code, and it is what proves the
lock is really taken: a no-op lock, a swapped or negated port query, or a
direct call to the bare clear all change the calls, not just the topology.

Exit 0 and one "ok" line, or exit 1 and one FAIL line per broken property.
"""
import re
import struct
import sys

HOST = "_ZN14NetworkManager10hostByNameEPKcR9IPAddress"
WRAP = "ar_dns_clear_cache_locked"
BARE = "ar_dns_clear_cache_bare"
OPS = "ar_core_lock_ops"
RUN = "_Z11coreLockRunRK11CoreLockOpsPFvvE"
GAI = "ar_lwip_getaddrinfo_counted"
PORT = ("ar_core_lock_stack_up", "ar_core_lock_caller_holds",
        "ar_core_lock_take", "ar_core_lock_give")
# What each port function must call, in order, as callee(a10). The constants
# are lwIP's sys_thread_core_lock_t (arch/sys_arch.h): 0 QUERY_HOLDER,
# 1 MARK_HOLDER, 2 UNMARK_HOLDER, 4 IS_TCPIP_INITIALIZED. LOCK_TCPIP_CORE() is
# sys_mutex_lock(&lock_tcpip_core) then MARK; UNLOCK is UNMARK then unlock.
EXPECT = {
    "ar_core_lock_stack_up":     (["sys_thread_tcpip(4)"], True),
    "ar_core_lock_caller_holds": (["sys_thread_tcpip(0)"], True),
    "ar_core_lock_take":         (["sys_mutex_lock(lock_tcpip_core)", "sys_thread_tcpip(1)"], False),
    "ar_core_lock_give":         (["sys_thread_tcpip(2)", "sys_mutex_unlock(lock_tcpip_core)"], False),
}

HEAD = re.compile(r"^([0-9a-f]+) <(.+)>:$")
INSN = re.compile(r"^\s*[0-9a-f]+:\t[0-9a-f ]+\t(\S+)\s*(.*)$")
LIT = re.compile(r"\([0-9a-f]+ <([^>]+)>\)\s*$")
TGT = re.compile(r"^[0-9a-f]+ <([^>]+)>$")


def functions(dis):
    """{name: [(mnemonic, operands)]} for every symbol range."""
    out, cur = {}, None
    for line in dis:
        m = HEAD.match(line)
        if m:
            cur = out.setdefault(m.group(2), [])
            continue
        m = INSN.match(line)
        if m and cur is not None:
            mn = m.group(1)
            cur.append((mn[:-2] if mn.endswith(".n") else mn, m.group(2).strip()))
    return out


def calls(insns):
    """[(callee, a10, a11)] and whether a2 held the last call's result at retw."""
    reg, seen, ret_ok = {}, [], None
    for mn, ops in insns:
        args = [a.strip() for a in ops.split(",")] if ops else []
        if mn == "movi" and len(args) == 2:
            reg[args[0]] = args[1]
        elif mn == "mov" and len(args) == 2:
            reg[args[0]] = reg.get(args[1], "?")
        elif mn == "l32r" and args:
            lit = LIT.search(ops)
            reg[args[0]] = lit.group(1) if lit else "?"
        elif mn in ("call0", "call4", "call8", "call12"):
            m = TGT.match(ops)
            seen.append((m.group(1) if m else "?", reg.get("a10", "?"), reg.get("a11", "?")))
            reg = {"a10": "ret"}
        elif mn in ("callx0", "callx4", "callx8", "callx12"):
            seen.append((reg.get(args[0], "?") if args else "?", reg.get("a10", "?"), reg.get("a11", "?")))
            reg = {"a10": "ret"}
        elif mn == "retw":
            ret_ok = reg.get("a2") == "ret"
        elif args:
            reg[args[0]] = "?"      # anything else that writes a register
    return seen, ret_ok


def read_words(elf_path, vaddr, n):
    """n little-endian 32-bit words at vaddr, from the section that holds it."""
    data = open(elf_path, "rb").read()
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x2E)
    for i in range(shnum):
        _, stype, _, addr, off, size = struct.unpack_from("<IIIIII", data, shoff + i * shentsize)
        if stype == 1 and addr <= vaddr and vaddr + 4 * n <= addr + size:   # SHT_PROGBITS
            return list(struct.unpack_from(f"<{n}I", data, off + vaddr - addr))
    return []


def main(dis_path, nm_path, elf_path):
    fails = []
    fn = functions(open(dis_path).read().splitlines())
    addr = {}
    for line in open(nm_path):
        p = line.split()
        if len(p) >= 3:
            addr[p[2]] = int(p[0], 16)

    for need in (HOST, WRAP, BARE, RUN, GAI) + PORT:
        if need not in fn:
            fails.append(f"{need} is not in the image")
    if OPS not in addr:
        fails.append(f"{OPS} is not in the image")

    graph = {name: calls(insns)[0] for name, insns in fn.items()}

    # 1. Only the bare helper refers to lwIP's clear, only the wrapper refers
    #    to the helper, and nothing calls the helper directly.
    for name, insns in fn.items():
        if name != BARE and any("<dns_clear_cache>" in ops for _, ops in insns):
            fails.append(f"{name} references dns_clear_cache outside the core lock")
        if name != WRAP and any(f"<{BARE}>" in ops for _, ops in insns):
            fails.append(f"{name} references {BARE}(): only {WRAP}() may")
        if any(c[0] == BARE for c in graph[name]):
            fails.append(f"{name} calls {BARE}() directly, without the core lock")
    if BARE in graph and [c[0] for c in graph[BARE]] != ["dns_clear_cache"]:
        fails.append(f"{BARE}() must make exactly one call, to dns_clear_cache: {graph[BARE]}")

    # 2. The wrapper runs the helper through coreLockRun with the port table.
    if WRAP in graph and (RUN, OPS, BARE) not in graph[WRAP]:
        fails.append(f"{WRAP}() does not call coreLockRun({OPS}, {BARE})")

    # 3. The port table holds the four port functions in CoreLockOps order.
    if OPS in addr and all(p in addr for p in PORT):
        words = read_words(elf_path, addr[OPS], 4)
        if words != [addr[p] for p in PORT]:
            fails.append(f"{OPS} is not {{stack_up, caller_holds, take, give}} in that order")

    # 4. Each port function makes exactly the lwIP port calls it stands for.
    for name, (want, returns) in EXPECT.items():
        if name not in fn:
            continue
        cs, ret_ok = calls(fn[name])
        got = [f"{c}({a10})" for c, a10, _ in cs]
        if got != want:
            fails.append(f"{name}() calls {got or 'nothing'}, expected {want}")
        if returns and not ret_ok:
            fails.append(f"{name}() does not return the port's answer unchanged")

    # 5. The core's hostByName goes through both redirects.
    if HOST in graph:
        callees = [c[0] for c in graph[HOST]]
        if WRAP not in callees:
            fails.append(f"NetworkManager::hostByName() does not call {WRAP}()")
        if "lwip_getaddrinfo" in callees or GAI not in callees:
            fails.append(f"NetworkManager::hostByName() does not resolve through {GAI}() "
                         "(the in-flight lookup count on /metrics would read 0)")
    if GAI in graph and "lwip_getaddrinfo" not in [c[0] for c in graph[GAI]]:
        fails.append(f"{GAI}() does not call lwip_getaddrinfo")

    for f in fails:
        print("FAIL " + f)
    if fails:
        host = [c[0] for c in graph.get(HOST, [])]
        if "dns_clear_cache" in host or (WRAP in fn and HOST in graph and WRAP not in host):
            # The Network library object was compiled without the redirect. The
            # linker then drops the whole wrapper (nothing references it), so
            # every other failure above follows from this one.
            print("HINT hostByName() was compiled without build_opt.h's redirect. Either the Network")
            print("     library object is STALE (arduino-cli and the IDE do not rebuild anything when")
            print("     only build_opt.h changes): rebuild with `arduino-cli compile --clean`, or delete")
            print("     the IDE's build folder for the sketch; or build_opt.h lacks the rule 42 lines")
            print("     (tools/policy-check.sh says which). Then check again.")
        else:
            print("HINT firmware/AirRadar/build_opt.h or src/net/dns_lock.cpp does not match rule 42.")
            print("     Never edit this check to pass.")
        return 1
    print(f"ok   hostByName() -> {WRAP}() -> coreLockRun({OPS}, {BARE}) -> dns_clear_cache; "
          "port glue calls sys_thread_tcpip(4)/(0), lock = sys_mutex_lock+MARK, unlock = UNMARK+sys_mutex_unlock")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2], sys.argv[3]))
