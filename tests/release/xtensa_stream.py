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
or call target. Every byte the stream holds was proved to be an instruction
by a path from an entry. Code reached only indirectly (a jump table, an
exception landing pad) is not in it. It assumes what compiled code
guarantees: inside a function symbol's range, an instruction that can fall
through is followed by an instruction. The assembler pads only where nothing
falls through (after a jump or a return), and pads elsewhere with no-ops.
Hand-written assembly that put data straight after such an instruction would
be decoded as code; where that went wrong, the overlap check below would most
likely see it, but it is an assumption, not a proof.

Its decoder is checked against objdump on every instruction objdump listed:
length, target and whether it can fall through. On any disagreement, or if the
stream overlaps itself, nothing is classified and every hit fails.
"""
import bisect
import re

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
    (bytes, mnemonic, operands)} of everything objdump decoded."""

    def __init__(self, segments, funcs, listing):
        self.listing = listing
        self._segs = sorted(segments)
        self._seg_at = [s[0] for s in self._segs]
        self._ext = self._extents(funcs)
        self._ext_at = [e[0] for e in self._ext]
        self.insns = self._walk(sorted({f[0] for f in funcs}))
        self._starts = sorted(self.insns)
        self.broken = self._disagreement() or self._overlap()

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
                    break
                at += n
        return insns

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
                return None
        return f" ({NOT_INSIDE})"
