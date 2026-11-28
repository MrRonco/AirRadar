# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""The ESP32-S3's real instruction stream, decoded from the image's bytes, for
rule 42's whole-image branch scan (tests/release/dns_clear_locked.py).

The scan tries every byte position as a call or j, so it also finds patterns
that straddle real instructions (rc8r4: a call12 made of the middle of a real
call8 in LVGL). To ignore one, it must be proved to lie inside a real
instruction, and objdump's listing cannot prove that: its linear sweep runs
straight through the alignment pad the assembler puts after a jump or a return
before the next branch target, and decodes the target as the middle of
something else. rc8r4 has 4,695 such branch targets (9,519 reachable
instructions the listing misplaces), so a real call right after a pad
routinely reads as "mid-instruction" in the listing.

So the stream is rebuilt here by recursive descent, the way a CPU can reach
it: from every function symbol's entry, follow fall-through until an
instruction that cannot fall through (j, jx, ret, retw, ill, rfe and the like,
erring towards stopping), and start again at every direct branch, jump, loop
or call target. The caller adds every C++ landing pad as an entry too
(eh_frame.py). Code reached only through a jump table is not in it.

Every instruction it holds has a path from an entry, under one assumption
that it does not prove: inside a function symbol's range, an instruction
that can fall through (a call included) is followed by an instruction.
Compiled code keeps it: the assembler pads with no-ops wherever execution can
fall through, and with anything only after a jump or a return. Data or
padding straight after a call to a function that never returns breaks it:
the walk decodes it as code, exactly as objdump does, so a real call inside
it that something reaches indirectly would sit "inside" an instruction both
decoders agree on. Two things narrow that: a landing pad there is walked (the
overlap then fails closed), and a hit is never ignored when a word stored in
the image points strictly inside an instruction of the same straight run
(a jump table case, a function pointer). What is left is a reach no table,
pointer or landing pad records, which is the computed-address case the
checker already lists as unseen.

Its decoder is checked against objdump on every instruction objdump listed:
length, target and whether it can fall through. On any disagreement, or if the
stream overlaps itself, nothing is classified and every hit fails.
"""
import bisect
import re
import struct

# objdump's spellings (".n" stripped) of instructions that never fall through.
STOP_MNEMONICS = {"j", "jx", "ret", "retw", "ill", "rfe", "rfue", "rfde", "rfwo", "rfwu",
                  "rfi", "rfme", "rfdo", "rfdd", "break", "syscall", "waiti"}
TARGET = re.compile(r"\b([0-9a-f]+) <[^>]+>$")
NOT_INSIDE = ("not inside a reachable instruction objdump also decoded: "
              "data, padding, or code reached only indirectly")


def sext(x, bits):
    x &= (1 << bits) - 1
    return x - (1 << bits) if x & (1 << (bits - 1)) else x


def _narrow(v, pc):
    """2-byte density instructions: op0 8-13."""
    op0, t, r = v & 0xF, (v >> 4) & 0xF, (v >> 12) & 0xF
    if op0 == 0xC and t & 0x8:                          # beqz.n / bnez.n
        return 2, pc + 4 + ((t & 3) << 4 | r), True
    if op0 == 0xD and r != 0:                           # ret.n retw.n break.n ill.n; nop.n
        return 2, None, r == 0xF and t == 3
    return 2, None, True


def _qrst(v):
    """op0 0. Of the ST0 group only CALLX, MOVSP, SYNC, RSIL and ANY/ALL fall
    through; ILL, RET, RETW, JX, RFE/RFI, BREAK, SYSCALL, WAITI and the
    reserved encodings stop the stream. RFDO/RFDD stop too."""
    t, r, op1, op2 = (v >> 4) & 0xF, (v >> 12) & 0xF, (v >> 16) & 0xF, (v >> 20) & 0xF
    if op1 == 0 and op2 == 0:
        return 3, None, (t >> 2 == 3) if r == 0 else (r in (1, 2, 6, 8, 9, 10, 11))
    return 3, None, not (op1 == 1 and op2 == 15 and r == 14)


def _si(v, pc):
    """op0 6: j, the BRI12/BRI8 branches, entry and the zero-overhead loops."""
    n, m, r = (v >> 4) & 3, (v >> 6) & 3, (v >> 12) & 0xF
    if n == 0:
        return 3, pc + 4 + sext(v >> 6, 18), False      # j
    if n == 1:
        return 3, pc + 4 + sext(v >> 12, 12), True      # beqz bnez bltz bgez
    if n == 2 or m >= 2:
        return 3, pc + 4 + sext(v >> 16, 8), True       # beqi bnei blti bgei, bltui bgeui
    if m == 0:
        return 3, None, True                            # entry
    if r in (0, 1):
        return 3, pc + 4 + sext(v >> 16, 8), True       # bf bt
    if r in (8, 9, 10):
        return 3, pc + 4 + ((v >> 16) & 0xFF), True     # loop loopnez loopgtz
    return 3, None, False                               # reserved


def decode(v, pc):
    """(length, direct target or None, can fall through) of the instruction
    whose first three bytes, little-endian, are v, at address pc."""
    op0 = v & 0xF
    if op0 >= 14:
        return 4, None, True                            # the S3's 32-bit PIE ops
    if op0 >= 8:
        return _narrow(v, pc)
    if op0 == 0:
        return _qrst(v)
    if op0 == 5:
        return 3, (pc & ~3) + (sext(v >> 6, 18) << 2) + 4, True   # call0/4/8/12
    if op0 == 6:
        return _si(v, pc)
    if op0 == 7:
        return 3, pc + 4 + sext(v >> 16, 8), True       # the RRI8 branches
    return 3, None, True


class Stream:
    """segments: [(address, bytes)] of the executable sections; funcs:
    [(start, end)] of every function symbol in them; listing: {address:
    (bytes, mnemonic, operands)} of everything objdump decoded; roots: more
    entries to walk (exception landing pads); data: [(address, bytes)] of
    every loaded section, searched for stored addresses; broken: a reason
    to classify nothing, decided by the caller (unreadable exception tables)."""

    def __init__(self, segments, funcs, listing, roots=(), data=None, broken=None):
        self.listing = listing
        self._segs = sorted(segments)
        self._seg_at = [s[0] for s in self._segs]
        self._data = sorted(data if data is not None else segments)
        self._ext = self._extents(funcs)
        self._ext_at = [e[0] for e in self._ext]
        self._stops = set()
        self.insns = self._walk(sorted({f[0] for f in funcs} | set(roots)))
        self._starts = sorted(self.insns)
        self._run = self._runs()
        self._suspect = None
        self.broken = broken or self._disagreement() or self._overlap()

    @staticmethod
    def _extents(funcs):
        out = []
        for a, e in sorted(funcs):
            if out and a <= out[-1][1]:
                out[-1][1] = max(out[-1][1], e)
            else:
                out.append([a, e])
        return out

    def _end(self, pc):
        i = bisect.bisect_right(self._ext_at, pc) - 1
        return self._ext[i][1] if i >= 0 and pc < self._ext[i][1] else None

    def word(self, pc):
        """The three bytes at pc, little-endian, or None outside the code."""
        i = bisect.bisect_right(self._seg_at, pc) - 1
        if i < 0:
            return None
        addr, blob = self._segs[i]
        b = blob[pc - addr:pc - addr + 3]
        return int.from_bytes(b.ljust(3, b"\0"), "little") if b else None

    def _walk(self, entries):
        insns, work = {}, list(entries)
        while work:
            at = work.pop()
            end = self._end(at)
            while end is not None and at < end and at not in insns:
                v = self.word(at)
                if v is None:
                    break
                n, target, falls = decode(v, at)
                if at + n > end:
                    break
                insns[at] = n
                if target is not None:
                    work.append(target)
                if not falls:
                    self._stops.add(at)
                    break
                at += n
        return insns

    def _runs(self):
        """For each stream start, in order, the id of its straight run: a run
        goes on while an instruction can fall through and the next one starts
        where it ends."""
        run, out, prev = -1, [], None
        for a in self._starts:
            if prev is None or prev in self._stops or prev + self.insns[prev] != a:
                run += 1
            out.append(run)
            prev = a
        return out

    def _container(self, pc):
        """Index of the stream instruction strictly containing pc, or None."""
        i = bisect.bisect_right(self._starts, pc) - 1
        if i >= 0 and self._starts[i] < pc < self._starts[i] + self.insns[self._starts[i]]:
            return i
        return None

    def _suspects(self):
        """{run id: (where, value)}: a 4-byte word anywhere in the loaded
        image, outside the stream's own instruction bytes, whose value lands
        strictly inside an instruction of that run. Whatever reaches that
        address (a jump table, a function pointer) enters the run out of step
        with the stream's decode, so nothing in the run is ignored."""
        if self._suspect is None:
            self._suspect = {}
            lo, hi = self._seg_at[0], self._segs[-1][0] + len(self._segs[-1][1])
            for addr, blob in self._data:
                for shift in range(4):
                    n = (len(blob) - shift) // 4
                    for k, (value,) in enumerate(struct.iter_unpack("<I", blob[shift:shift + 4 * n])):
                        if not lo <= value < hi or value in self.insns:
                            continue
                        i, at = self._container(value), addr + shift + 4 * k
                        if i is not None and self._container(at) is None and at not in self.insns:
                            run = self._run[i]
                            self._suspect[run] = min(self._suspect.get(run, (at, value)), (at, value))
        return self._suspect

    def stored_at(self, value):
        """Every address in the loaded image holding value as a 4-byte word."""
        pat, out = struct.pack("<I", value), []
        for addr, blob in self._data:
            i = blob.find(pat)
            while i >= 0:
                out.append(addr + i)
                i = blob.find(pat, i + 1)
        return out

    def describe(self, pc):
        """Where to start reading a hit the stream did not prove."""
        i = bisect.bisect_right(self._starts, pc) - 1
        near = f"{self._starts[i]:#x}" if i >= 0 else "none"
        v = self.word(pc)
        raw = " ".join(f"{(v >> s) & 0xFF:02x}" for s in (0, 8, 16)) if v is not None else "?"
        stored = ", ".join(f"{a:#x}" for a in self.stored_at(pc)[:4]) or "none"
        return f" [nearest stream start before it {near}; bytes {raw}; stored as a word at: {stored}]"

    def _disagreement(self):
        for at in sorted(self.listing):
            n, mn, ops = self.listing[at]
            v = self.word(at)
            if mn == ".byte" or v is None:
                continue
            length, target, falls = decode(v, at)
            m = TARGET.search(ops) if mn != "l32r" else None
            listed = int(m.group(1), 16) if m else None
            if (length, target) != (n, listed) or (falls and mn in STOP_MNEMONICS):
                return (f"the stream decoder disagrees with objdump at {at:#x} ({mn} {ops}: "
                        f"objdump {n} bytes, target {listed and hex(listed)}; decoder {length} "
                        f"bytes, target {target and hex(target)}, falls through {falls})")
        return None

    def _overlap(self):
        for a, b in zip(self._starts, self._starts[1:]):
            if a + self.insns[a] > b:
                return f"the decoded stream overlaps itself at {b:#x}"
        for a in self._starts:
            if self.listing.get(a, (0, ""))[1] == ".byte":
                return f"the decoded stream starts an instruction at {a:#x}, where objdump could not decode one"
        return None

    def classify(self, pc):
        """None if a call/j pattern at pc is proved to be the inside of a real
        instruction; otherwise the reason it is not, "" for an instruction
        boundary in either decode."""
        if pc in self.listing or pc in self.insns:
            return ""
        if self.broken:
            return f" (not classified: {self.broken})"
        i = bisect.bisect_right(self._starts, pc) - 1
        if i >= 0:
            s = self._starts[i]
            if pc < s + self.insns[s] and self.listing.get(s, (0,))[0] == self.insns[s]:
                return self._veto(i)
        return f" ({NOT_INSIDE})"

    def _veto(self, i):
        """None, or why a hit inside stream instruction i is still not ignored."""
        hit = self._suspects().get(self._run[i])
        if hit is None:
            return None
        return (f" (inside a reachable instruction, but the word at {hit[0]:#x} holds {hit[1]:#x}, "
                "inside the same straight run of the stream: code entered there may be out of "
                "step with this decode)")
