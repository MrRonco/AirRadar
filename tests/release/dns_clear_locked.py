# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Rule 42 on the linked image: read by tests/release/dns-clear-locked.sh.

Input: the objdump -d text of the image (property tables removed, so every
symbol's range decodes as code), `nm -S` output, and the ELF itself.

What it establishes, and how:

1. The glue is straight-line. The four port functions, the bare helper and
   the wrapper must decode, from their own start address, into instructions
   that tile their `nm -S` size exactly, every one from a short allowlist with
   no branch, jump, loop or conditional move, ending in retw. With no control
   flow there is one path through each, so the calls listed below are the
   calls made, in that order, every time. A decode that loses sync (padding,
   data) shows up as an instruction off the allowlist or a gap, and fails.
   retw is allowed only as the last instruction: anything after an early
   return would be counted as called without ever running.
   (Round 2 listed calls without this, and the security re-check found a lock
   taken on alternate calls, and an unlocked else-branch that objdump never
   printed, both passing.)
2. Each glue function makes exactly its calls, with the argument registers
   followed through movi, mov and l32r: the port functions their lwIP port
   calls, the bare helper dns_clear_cache() alone, the wrapper
   coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare) then
   ar_dns_note_clear(). The table holds the port functions in order.
3. Nothing else reaches the bare helper or lwIP's clear, checked over the
   whole image rather than the disassembly: every byte position of every
   executable section is tried as a call0/4/8/12 or j whose target is either
   function's entry, and every byte position of every loaded section as its
   address word (what l32r+callx, a function pointer or a table needs). The
   only places allowed are the call inside the bare helper, the literal the
   wrapper loads, and .eh_frame's pc_begin fields (unwind data, not code).
   The byte scan also finds patterns made of parts of real instructions
   (rc8r4: a call12 in the middle of LVGL's call8 lv_obj_transform_point;
   about one build in seven had one). Such a hit is ignored, and counted,
   only if it lies strictly inside an instruction that both decoders hold
   with the same start and length: objdump's listing, and the stream rebuilt
   by recursive descent (tests/release/xtensa_stream.py) from every function
   entry and every C++ landing pad in .eh_frame (tests/release/eh_frame.py),
   following fall-through plus every direct branch, jump, loop and call
   target. objdump alone cannot be trusted for this: its linear sweep runs
   through the alignment pad that follows a jump or a return and shows the
   real instruction at the next branch target as the middle of another. In
   rc8r4 that is 4,695 branch targets and 9,519 reachable instructions.
   Even then the hit is not ignored if any word stored in the image, outside
   the stream's own instruction bytes, points strictly inside an instruction
   of the same straight run (fall-through to the next stop): something enters
   that run out of step with the decode, such as a jump table case.
   A hit at an instruction boundary of either decode fails. The stream's
   decoder is checked against every instruction objdump listed (length,
   target, fall-through); if it disagrees anywhere, the stream overlaps
   itself, or the exception tables cannot be read or found (an .eh_frame
   section without its __eh_frame symbol; eh_frame.py lists what it reads,
   and caps the walk at 1 MiB), no hit is ignored.
   THE ASSUMPTION, which this does not prove: inside a function symbol's
   range, an instruction that can fall through (a call included) is followed
   by an instruction. Compiled code keeps it (the assembler pads with no-ops
   wherever execution can fall through, and with anything only after a jump
   or a return). Data or padding straight after a call to a function that
   never returns breaks it: the stream walks into it as code, exactly as
   objdump does. A real call there that something reaches indirectly, with
   no landing pad and no stored word outside the stream's own instruction
   bytes pointing at it, would be ignored. That includes an inline table
   inside the function itself: the stream decodes its words as code, and
   words inside stream instructions cannot veto, because code spells
   code-range values constantly. test_dns_clear_decode.py pins both cases.
   Still over-approximated, so these fail although they may be coincidences:
   patterns in bytes no function symbol covers (literal pools, padding,
   vectors), in a function objdump did not list, in code reached only
   through a jump table, and in a run a stored word enters out of step.
   Measured with 3,000 function entries as pretend targets on rc7 and
   rc8r3/r4, a target had a non-boundary pattern 7-9% of the time before and
   1.1-1.5% after, so a build (two targets) still stops falsely about once in
   35-50. A FAIL line for such a pattern names the nearest stream start, the
   bytes and any word that stores the address: decode from there, never from
   the whole listing; never edit the check to pass. The address word scan is
   unchanged: a coincidental word in code measured 0.07% per target, and
   dropping unaligned or in-code words would miss a packed pointer.
4. The core's hostByName() calls the wrapper and resolves through
   ar_lwip_getaddrinfo_counted().

What it cannot see: an address computed at run time (a constant plus an
offset, built by arithmetic), a call into the middle of a function, a real
call hidden in the bytes of another real instruction (code that jumps into
the middle of its own instructions), or a real call in data-like bytes after
a non-returning call that only an unrecorded indirect path reaches (the
assumption above). All need code written to defeat the check, or
hand-written assembly; review is the guard there.

Exit 0 and one "ok" line, or exit 1 and one FAIL line per broken property
and a "note" line; both say how many byte patterns were ignored.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # -I drops the script's directory
from xtensa_stream import Stream, decode  # noqa: E402,F401  (decode: for the fixture tests)
from eh_frame import landing_pads  # noqa: E402

HOST = "_ZN14NetworkManager10hostByNameEPKcR9IPAddress"
WRAP = "ar_dns_clear_cache_locked"
BARE = "ar_dns_clear_cache_bare"
NOTE = "ar_dns_note_clear"
OPS = "ar_core_lock_ops"
RUN = "_Z11coreLockRunRK11CoreLockOpsPFvvE"
GAI = "ar_lwip_getaddrinfo_counted"
CLEAR = "dns_clear_cache"
PORT = ("ar_core_lock_stack_up", "ar_core_lock_caller_holds",
        "ar_core_lock_take", "ar_core_lock_give")
GLUE = PORT + (BARE, WRAP)
# Straight-line instructions only. Anything else in the glue -- a branch,
# jump, loop, conditional move, call0/4/12, or a mis-decode -- fails.
ALLOWED = {"entry", "movi", "mov", "l32r", "l32i", "memw", "call8", "callx8", "retw", "nop"}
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
# The reasons stray_branches() gives for a hit that is not an instruction boundary.
UNPROVEN = ("(not inside", "(not classified", "(inside a reachable instruction, but")
SHF_ALLOC, SHF_EXECINSTR, SHT_PROGBITS, SHT_SYMTAB, STT_FUNC = 0x2, 0x4, 1, 2, 2

HEAD = re.compile(r"^([0-9a-f]+) <(.+)>:$")
INSN = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f ]+?)\s*\t(\S+)\s*(.*)$")
GAP = re.compile(r"^\s*\.\.\.\s*$")
LIT = re.compile(r"\(([0-9a-f]+) <([^>]+)>\)\s*$")
LITADDR = re.compile(r"^\S+,\s*([0-9a-f]+)\b")
TGT = re.compile(r"^[0-9a-f]+ <([^>]+)>$")


def functions(dis):
    """{name: [(addr, nbytes, mnemonic, operands) or None for a gap]}."""
    out, cur = {}, None
    for line in dis:
        m = HEAD.match(line)
        if m:
            cur = out.setdefault(m.group(2), [])
            continue
        if cur is None:
            continue
        m = INSN.match(line)
        if m:
            mn, ops = m.group(3), m.group(4).strip()
            mn = mn[:-2] if mn.endswith(".n") else mn
            regs = [a.strip() for a in ops.split(",")]
            if mn == "or" and len(regs) == 3 and regs[1] == regs[2]:
                mn, ops = "mov", f"{regs[0]}, {regs[1]}"     # objdump spells 3-byte mov as or
            cur.append((int(m.group(1), 16), len(m.group(2).replace(" ", "")) // 2, mn, ops))
        elif GAP.match(line):
            cur.append(None)
    return out


def calls(insns):
    """[(callee, a10, a11)], whether a2 held the last call's result at retw,
    and the literal addresses each l32r loaded, as {value symbol: {address}}."""
    reg, seen, ret_ok, lits = {}, [], None, {}
    for ins in insns:
        if ins is None:
            continue
        _, _, mn, ops = ins
        args = [a.strip() for a in ops.split(",")] if ops else []
        if mn == "movi" and len(args) == 2:
            reg[args[0]] = args[1]
        elif mn == "mov" and len(args) == 2:
            reg[args[0]] = reg.get(args[1], "?")
        elif mn == "l32r" and args:
            lit, at = LIT.search(ops), LITADDR.match(ops)
            reg[args[0]] = lit.group(2) if lit else "?"
            if lit and at:
                lits.setdefault(lit.group(2), set()).add(int(at.group(1), 16))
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
    return seen, ret_ok, lits


class Elf:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        shoff, = struct.unpack_from("<I", d, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 0x2E)
        self.raw = [struct.unpack_from("<10I", d, shoff + i * shentsize) for i in range(shnum)]
        stroff = self.raw[shstrndx][4]
        self.sections = []
        for name, typ, flags, addr, off, size in (r[:6] for r in self.raw):
            end = d.index(b"\0", stroff + name)
            self.sections.append((d[stroff + name:end].decode(), typ, flags, addr, off, size))
        self._stream = None

    def loaded(self):
        return [s for s in self.sections if s[1] == SHT_PROGBITS and s[2] & SHF_ALLOC]

    def words(self, vaddr, n):
        for _, _, _, addr, off, size in self.loaded():
            if addr <= vaddr and vaddr + 4 * n <= addr + size:
                return list(struct.unpack_from(f"<{n}I", self.data, off + vaddr - addr))
        return []

    def code(self):
        """[(address, bytes)] of every executable section."""
        return [(addr, self.data[off:off + size]) for _, _, flags, addr, off, size in self.loaded()
                if flags & SHF_EXECINSTR]

    def function_ranges(self):
        """[(start, end)] of every sized function symbol inside an executable section."""
        code = [(a, a + len(b)) for a, b in self.code()]
        out = set()
        for typ, off, size, link in ((r[1], r[4], r[5], r[6]) for r in self.raw):
            if typ != SHT_SYMTAB:
                continue
            for k in range(16, size - 15, 16):          # entry 0 is the null symbol
                _, value, sz, info = struct.unpack_from("<IIIB", self.data, off + k)
                if info & 0xF == STT_FUNC and sz and any(a <= value and value + sz <= e for a, e in code):
                    out.add((value, value + sz))
        return sorted(out)

    def read(self, vaddr, n):
        """n bytes at vaddr from a loaded section, or ValueError."""
        for _, _, _, addr, off, size in self.loaded():
            if addr <= vaddr and vaddr + n <= addr + size:
                return self.data[off + vaddr - addr:off + vaddr - addr + n]
        raise ValueError(f"{n} byte(s) at {vaddr:#x} are in no loaded section")

    def symbol(self, name):
        """The value of the first symbol called name, or None."""
        want = name.encode()
        for typ, off, size, link in ((r[1], r[4], r[5], r[6]) for r in self.raw):
            if typ != SHT_SYMTAB:
                continue
            stroff = self.raw[link][4]
            for k in range(16, size - 15, 16):
                at, value = struct.unpack_from("<II", self.data, off + k)
                if self.data[stroff + at:stroff + at + len(want) + 1] == want + b"\0":
                    return value
        return None

    def stream(self, fn):
        """The reachable instruction stream, checked against fn (functions()'s
        listing), with every exception landing pad as an extra entry. Built
        once: it walks the whole image."""
        if self._stream is None or self._stream[0] is not fn:
            listing = {i[0]: i[1:] for insns in fn.values() for i in insns if i}
            pads, broken = self.landing_pads()
            data = [(addr, self.data[off:off + size]) for _, _, _, addr, off, size in self.loaded()]
            self._stream = (fn, Stream(self.code(), self.function_ranges(), listing,
                                       roots=pads, data=data, broken=broken))
        return self._stream[1]

    def landing_pads(self):
        """(pads, None), or (set(), why) when the exception tables exist but
        cannot be read: then the stream is broken and classifies nothing."""
        eh = self.symbol("__eh_frame")
        if eh is None:
            tables = [s[0] for s in self.sections if s[0].startswith(".eh_frame") and s[5]]
            if tables:
                return set(), (f"the image has an {tables[0]} section but no __eh_frame "
                               "symbol, so its landing pads cannot be found")
            return set(), None
        try:
            return landing_pads(self.read, eh), None
        except ValueError as e:
            return set(), f"the exception tables could not be read ({e})"

    def word_hits(self, value):
        """Every byte position, in every loaded section, holding value."""
        pat, hits = struct.pack("<I", value), []
        for _, _, _, addr, off, size in self.loaded():
            blob = self.data[off:off + size]
            i = blob.find(pat)
            while i >= 0:
                hits.append(addr + i)
                i = blob.find(pat, i + 1)
        return hits

    def branch_hits(self, target):
        """Every byte position, in every executable section, that decodes as
        call0/4/8/12 or j to target. An over-approximation: a real call is
        always found, and so is a coincidental pattern straddling real
        instructions (about one build in seven); stray_branches() sorts them."""
        hits = []
        for _, typ, flags, addr, off, size in self.loaded():
            if not flags & SHF_EXECINSTR:
                continue
            blob = self.data[off:off + size]
            for i in range(size - 2):
                v = blob[i] | blob[i + 1] << 8 | blob[i + 2] << 16
                op0, n = v & 0xF, (v >> 4) & 3
                if op0 not in (5, 6) or (op0 == 6 and n != 0):
                    continue
                o = v >> 6
                o = o - 0x40000 if o & 0x20000 else o
                pc = addr + i
                t = ((pc & ~3) + (o << 2) + 4) if op0 == 5 else (pc + o + 4)
                if t == target:
                    hits.append((pc, f"call{n * 4}" if op0 == 5 else "j"))
        return hits

    def fde_pc_begin(self, start):
        """Addresses of the pc_begin field of every FDE in .eh_frame."""
        out = set()
        for _, _, _, addr, off, size in self.loaded():
            if not addr <= start < addr + size:
                continue
            p = start
            while p + 8 <= addr + size:
                length, cie = struct.unpack_from("<II", self.data, off + p - addr)
                if length in (0, 0xFFFFFFFF):
                    break
                if cie != 0:
                    out.add(p + 8)
                p += 4 + length
        return out


def straight_line(name, insns, start, size):
    """Failures if insns is not one straight run tiling [start, start+size)."""
    if not insns or insns[0] is None or insns[0][0] != start:
        return [f"{name}() does not decode from its start address"]
    at, bad = start, []
    for ins in insns:
        if at >= start + size:
            break                               # padding after the function
        if ins is None or ins[0] != at:
            return [f"{name}() does not decode contiguously at {at:#x}: the glue must be plain code"]
        a, n, mn, _ = ins
        if mn not in ALLOWED:
            bad.append(f"{mn} at {a:#x}")
        elif mn == "retw" and a + n != start + size:
            # Code after it never runs, but would still be counted as called
            # (round-3 re-check R3-1).
            bad.append(f"retw at {a:#x} before the end")
        at += n
    if at != start + size:
        return [f"{name}() decodes to {at - start} bytes, nm says {size}"]
    last = [i for i in insns if i is not None and i[0] < start + size][-1]
    if last[2] != "retw":
        bad.append(f"ends in {last[2]}, not retw")
    if bad:
        return [f"{name}() is not straight-line ({', '.join(bad)}): the glue must be one straight path"]
    return []


def stray_branches(elf, fn, target, name, referrer, inside):
    """Property 3's branch half: ([failure], ignored) for every call0/4/8/12
    or j encoding in the image that reaches target from outside `inside`
    (a range of addresses allowed to call it). A hit is ignored only when the
    reachable stream proves it is the inside of a real instruction that
    objdump decoded the same way (xtensa_stream.Stream.classify); every other
    hit fails, with the reason when it is not an instruction boundary."""
    fails, ignored = [], 0
    for pc, kind in elf.branch_hits(target):
        if pc in inside:
            continue
        stream = elf.stream(fn)
        why = stream.classify(pc)
        if why is None:
            ignored += 1
        else:
            detail = stream.describe(pc) if why else ""
            fails.append(f"{kind} to {name} at {pc:#x}, outside {referrer}(){why}{detail}")
    return fails, ignored


def main(dis_path, nm_path, elf_path):
    fails = []
    fn = functions(open(dis_path).read().splitlines())
    addr, size = {}, {}
    for line in open(nm_path):
        p = line.split()
        if len(p) >= 4:
            addr[p[3]], size[p[3]] = int(p[0], 16), int(p[1], 16)
        elif len(p) == 3:
            addr.setdefault(p[2], int(p[0], 16))
    elf = Elf(elf_path)

    for need in (HOST, WRAP, BARE, NOTE, RUN, GAI, CLEAR) + PORT:
        if need not in fn:
            fails.append(f"{need} is not in the image")
    if OPS not in addr:
        fails.append(f"{OPS} is not in the image")

    graph = {name: calls(insns)[0] for name, insns in fn.items()}

    # 1. Straight-line glue.
    for g in GLUE:
        if g in fn and g in addr:
            fails += straight_line(g, fn[g], addr[g], size.get(g, 0))

    # 2. Exact calls.
    for name, (want, returns) in EXPECT.items():
        if name not in fn:
            continue
        cs, ret_ok, _ = calls(fn[name])
        got = [f"{c}({a10})" for c, a10, _ in cs]
        if got != want:
            fails.append(f"{name}() calls {got or 'nothing'}, expected {want}")
        if returns and not ret_ok:
            fails.append(f"{name}() does not return the port's answer unchanged")
    if BARE in graph and [c[0] for c in graph[BARE]] != [CLEAR]:
        fails.append(f"{BARE}() must make exactly one call, to {CLEAR}: {graph[BARE]}")
    if WRAP in graph:
        w = graph[WRAP]
        if [c[0] for c in w] != [RUN, NOTE] or w[0][1:] != (OPS, BARE):
            fails.append(f"{WRAP}() must call exactly coreLockRun({OPS}, {BARE}) then {NOTE}(): {w}")
    if OPS in addr and all(p in addr for p in PORT):
        if elf.words(addr[OPS], 4) != [addr[p] for p in PORT]:
            fails.append(f"{OPS} is not {{stack_up, caller_holds, take, give}} in that order")

    # 3. Whole image: who can reach the bare helper and lwIP's clear.
    fde = elf.fde_pc_begin(addr["__eh_frame"]) if "__eh_frame" in addr else set()
    sole = {BARE: WRAP, CLEAR: BARE}            # the one function allowed to refer to each
    ignored = 0
    for target, referrer in sole.items():
        if target not in addr:
            continue
        # With the referrer missing (a stale or pre-rule-42 image) nothing is allowed.
        lo = addr.get(referrer, 0)
        hi = lo + size.get(referrer, 0) if referrer in addr else 0
        inside = range(lo, hi) if target == CLEAR else range(0)
        stray, n = stray_branches(elf, fn, addr[target], target, referrer, inside)
        fails, ignored = fails + stray, ignored + n
        allowed = fde | (calls(fn[referrer])[2].get(target, set()) if referrer in fn else set())
        for at in elf.word_hits(addr[target]):
            if at not in allowed:
                fails.append(f"the address of {target} is stored at {at:#x}: only {referrer}()'s literal may hold it")
    for name, insns in fn.items():
        if name != BARE and any(f"<{CLEAR}>" in i[3] for i in insns if i):
            fails.append(f"{name} references {CLEAR} outside the core lock")
        if name != WRAP and any(f"<{BARE}>" in i[3] for i in insns if i):
            fails.append(f"{name} references {BARE}(): only {WRAP}() may")

    # 4. The core's hostByName goes through both redirects.
    if HOST in graph:
        callees = [c[0] for c in graph[HOST]]
        if WRAP not in callees:
            fails.append(f"NetworkManager::hostByName() does not call {WRAP}()")
        if "lwip_getaddrinfo" in callees or GAI not in callees:
            fails.append(f"NetworkManager::hostByName() does not resolve through {GAI}() "
                         "(the in-flight lookup count on /metrics would read 0)")
    if GAI in graph and "lwip_getaddrinfo" not in [c[0] for c in graph[GAI]]:
        fails.append(f"{GAI}() does not call lwip_getaddrinfo")

    coincidences = (f"{ignored} call/j byte pattern(s) inside reachable instructions ignored"
                    if ignored else "no call/j byte pattern needed ignoring")
    for f in dict.fromkeys(fails):
        print("FAIL " + f)
    if fails:
        print(f"note {coincidences}")
        host = [c[0] for c in graph.get(HOST, [])]
        if CLEAR in host or (WRAP in fn and HOST in graph and WRAP not in host):
            # The Network library object was compiled without the redirect. The
            # linker then drops the whole wrapper (nothing references it), so
            # every other failure above follows from this one.
            print("HINT hostByName() was compiled without build_opt.h's redirect. Either the Network")
            print("     library object is STALE (arduino-cli and the IDE do not rebuild anything when")
            print("     only build_opt.h changes): rebuild with `arduino-cli compile --clean`, or delete")
            print("     the IDE's build folder for the sketch; or build_opt.h lacks the rule 42 lines")
            print("     (tools/policy-check.sh says which). Then check again.")
        elif all(any(r in f for r in UNPROVEN) for f in fails):
            print("HINT every failure is a call/j byte pattern that is not an instruction boundary but")
            print("     that the check could not show lies inside a real instruction. Decode it from the")
            print("     nearest stream start its FAIL line names (objdump -d --start-address=<that>),")
            print("     or from a branch target or stored address before it. Do not trust objdump's")
            print("     whole-image listing there: it loses sync after alignment pads and shows a real")
            print("     call as the middle of another instruction. A stored word at the hit means")
            print("     something can enter there. Never edit this check to pass.")
        else:
            print("HINT firmware/AirRadar/build_opt.h or src/net/dns_lock.cpp does not match rule 42.")
            print("     Never edit this check to pass.")
        return 1
    print(f"ok   hostByName() -> {WRAP}() -> coreLockRun({OPS}, {BARE}) -> {CLEAR}; glue straight-line; "
          f"lock = sys_mutex_lock+MARK, unlock = UNMARK+sys_mutex_unlock; nothing else reaches the clear "
          f"({coincidences})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2], sys.argv[3]))
