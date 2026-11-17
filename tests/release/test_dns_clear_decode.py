# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Synthetic fixtures for rule 42's whole-image branch scan (property 3 of
tests/release/dns_clear_locked.py).

The scan tries every byte position as a call0/4/8/12 or j, so it also finds
byte patterns that straddle real instructions. Those must be told apart from
real calls WITHOUT trusting objdump's linear sweep, which loses sync after
every alignment pad the assembler puts after a jump or a return. Each fixture
is a tiny ELF (one .text section and a symbol table) plus the listing objdump
would print for it, written out by hand.

  python3 -I tests/release/test_dns_clear_decode.py [-v]

dns-clear-locked.sh runs this before every check, so a checker whose fixtures
fail never gets to read an image.
"""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dns_clear_locked as dcl  # noqa: E402

BASE = 0x42000000
TEXT = 0x200                      # bytes of .text in every fixture
BARE = BASE + 0x100               # the function every stray call aims at
ENTRY = bytes([0x36, 0x41, 0x00])  # entry a1, 32
RETW_N = bytes([0x1D, 0xF0])       # retw.n
OR_A10 = bytes([0x00, 0xA0, 0x20])  # or a10, a0, a0: its first byte is 0x00


def call8(pc, target):
    off = (target - 4 - (pc & ~3)) >> 2
    v = 0x25 | (off & 0x3FFFF) << 6
    return bytes([v & 0xFF, v >> 8 & 0xFF, v >> 16 & 0xFF])


def jump(pc, target):
    v = 0x06 | ((target - pc - 4) & 0x3FFFF) << 6
    return bytes([v & 0xFF, v >> 8 & 0xFF, v >> 16 & 0xFF])


def beqz_n(pc, target, reg=2):
    imm = target - pc - 4
    assert 0 <= imm < 64
    return bytes([(0x8 | imm >> 4) << 4 | 0xC, (imm & 0xF) << 4 | reg])


def host(pc, target):
    """A real 3-byte store whose last two bytes, with the next instruction's
    first byte (0x00, for a target this close), spell call8 target at pc+1:
    lv_obj_get_transformed_area's false hit, in miniature."""
    c = call8(pc + 1, target)
    assert c[2] == 0x00
    return bytes([0x22, c[0], c[1]])


HOST_ROW = (3, "movi", "a2, 0x50f")   # how objdump lists host() for a call 0xfc bytes ahead


class Fixture:
    """Code bytes, function symbols and an objdump-style listing."""

    def __init__(self):
        self.text = bytearray(TEXT)
        self.syms = []                # (name, addr, size)
        self.blocks = []              # (name, addr, [(addr, nbytes, mnemonic, operands)])
        self.function("bare", BARE, ENTRY + RETW_N,
                      [(3, "entry", "a1, 32"), (2, "retw.n", "")])

    def put(self, addr, data):
        self.text[addr - BASE:addr - BASE + len(data)] = data

    def function(self, name, addr, code, listing, size=None):
        """listing: [(nbytes, mnemonic, operands)] laid end to end from addr,
        exactly as objdump's linear sweep would print it (sync or not)."""
        self.put(addr, code)
        self.syms.append((name, addr, len(code) if size is None else size))
        self.listing(name, addr, listing)

    def listing(self, name, addr, listing):
        rows, at = [], addr
        for n, mn, ops in listing:
            rows.append((at, n, mn, ops))
            at += n
        self.blocks.append((name, addr, rows))

    def dis_lines(self):
        out = []
        for name, addr, rows in sorted(self.blocks, key=lambda b: b[1]):
            out.append(f"{addr:08x} <{name}>:")
            for at, n, mn, ops in rows:
                raw = bytes(self.text[at - BASE:at - BASE + n])[::-1].hex()
                out.append(f"{at:8x}:\t{raw:<14}\t{mn}\t{ops}".rstrip())
        return out

    def elf_bytes(self):
        strtab, names = b"\0", []
        for name, _, _ in self.syms:
            names.append(len(strtab))
            strtab += name.encode() + b"\0"
        symtab = bytes(16) + b"".join(
            struct.pack("<IIIBBH", off, addr, size, 0x12, 0, 1)   # GLOBAL FUNC in .text
            for off, (_, addr, size) in zip(names, self.syms))
        shstr = b"\0.text\0.symtab\0.strtab\0.shstrtab\0"
        body = [bytes(self.text), symtab, strtab, shstr]
        offs, at = [], 52
        for b in body:
            offs.append(at)
            at += len(b)
        shoff = at
        sh = [bytes(40),
              struct.pack("<10I", 1, 1, 0x6, BASE, offs[0], len(body[0]), 0, 0, 4, 0),
              struct.pack("<10I", 7, 2, 0, 0, offs[1], len(body[1]), 3, 1, 4, 16),
              struct.pack("<10I", 15, 3, 0, 0, offs[2], len(body[2]), 0, 0, 1, 0),
              struct.pack("<10I", 23, 3, 0, 0, offs[3], len(body[3]), 0, 0, 1, 0)]
        head = (b"\x7fELF\x01\x01\x01" + bytes(9) +
                struct.pack("<HHIIIIIHHHHHH", 2, 94, 1, BASE, 0, shoff, 0, 52, 0, 0, 40, len(sh), 4))
        return head + b"".join(body) + b"".join(sh)

    def scan(self, inside=range(0)):
        """(failures, ignored) for calls to bare() from outside `inside`."""
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "fixture.elf")
            with open(path, "wb") as f:
                f.write(self.elf_bytes())
            elf = dcl.Elf(path)
            fn = dcl.functions(self.dis_lines())
            return dcl.stray_branches(elf, fn, BARE, "bare", "wrapper", inside)


def coincidence(fx, name="f", addr=BASE):
    """f: entry; a store hiding call8 bare at +4; or; retw.n. Returns the
    address of the false hit."""
    fx.function(name, addr, ENTRY + host(addr + 3, BARE) + OR_A10 + RETW_N,
                [(3, "entry", "a1, 32"), HOST_ROW, (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
    return addr + 4


def boundary(pc):
    return f"call8 to bare at {pc:#x}, outside wrapper()"


class StrayBranches(unittest.TestCase):

    def test_misaligned_pattern_inside_a_real_instruction_is_ignored(self):
        fx = Fixture()
        coincidence(fx)
        self.assertEqual(fx.scan(), ([], 1))

    def test_real_call_at_an_instruction_boundary_fails(self):
        fx = Fixture()
        fx.function("f", BASE, ENTRY + call8(BASE + 3, BARE) + RETW_N,
                    [(3, "entry", "a1, 32"), (3, "call8", f"{BARE:x} <bare>"), (2, "retw.n", "")])
        self.assertEqual(fx.scan(), ([boundary(BASE + 3)], 0))

    def test_real_call_beside_a_coincidence_fails_and_the_coincidence_is_counted(self):
        fx = Fixture()
        real = BASE + 9
        fx.function("f", BASE, ENTRY + host(BASE + 3, BARE) + OR_A10 + call8(real, BARE) + RETW_N,
                    [(3, "entry", "a1, 32"), HOST_ROW, (3, "or", "a10, a0, a0"),
                     (3, "call8", f"{BARE:x} <bare>"), (2, "retw.n", "")])
        self.assertEqual(fx.scan(), ([boundary(real)], 1))

    def test_pattern_in_a_literal_pool_after_the_function_fails(self):
        # Bytes past f's symbol size are data (the next function's literals),
        # even though objdump decodes them as part of f's block, and even
        # though the pattern is mid-instruction in that decode.
        fx = Fixture()
        lit = BASE + 8
        fx.function("f", BASE, ENTRY + RETW_N + bytes(3) + host(lit, BARE) + bytes([0x00]),
                    [(3, "entry", "a1, 32"), (2, "retw.n", ""), (3, "ill", ""),
                     (3, "s32i", "a2, a5, 0x3c"), (3, "ill", "")], size=5)
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(lit + 1) + " (not inside"), fails[0])

    def test_pattern_in_a_function_objdump_never_decoded_fails(self):
        # The stream walks the bytes from the symbol, but with no listing to
        # agree with, nothing there is classified.
        fx = Fixture()
        coincidence(fx)
        fx.blocks = [b for b in fx.blocks if b[0] != "f"]
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertIn("(not inside", fails[0])

    def test_real_call_after_an_alignment_pad_fails_where_objdump_lost_sync(self):
        # f: entry; beqz.n a2, L; retw.n; one pad byte; L: call8 bare; retw.n.
        # objdump runs straight through the pad, so the real call8 at L is the
        # middle of a 3-byte instruction in its listing. The branch to L is
        # what proves L is an instruction: trusting the listing here would
        # ignore a real call (onAllocFailed and 4,694 other branch targets in
        # rc8r4 have exactly this shape).
        fx = Fixture()
        label = BASE + 8
        code = ENTRY + beqz_n(BASE + 3, label) + RETW_N + bytes([0x00]) + call8(label, BARE) + RETW_N
        fx.function("f", BASE, code,
                    [(3, "entry", "a1, 32"), (2, "beqz.n", f"a2, {label:x} <f+0x8>"),
                     (2, "retw.n", ""), (3, "ee.garbage", ""), (3, "subx8", "a1, a13, a0")])
        self.assertEqual(fx.scan(), ([boundary(label)], 0))

    def test_pattern_in_code_no_direct_branch_reaches_fails(self):
        # After retw.n, in sync, but nothing branches there: a jump table's
        # case or a landing pad. Without a proof it is an instruction stream,
        # nothing in it is ignored.
        fx = Fixture()
        code = ENTRY + RETW_N + host(BASE + 5, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code,
                    [(3, "entry", "a1, 32"), (2, "retw.n", ""), HOST_ROW,
                     (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(BASE + 6) + " (not inside"), fails[0])

    def test_decoder_disagreeing_with_objdump_classifies_nothing(self):
        # objdump says a 0xF-group instruction is 3 bytes where the stream
        # decoder says 4: a toolchain the decoder does not match. Fail closed.
        fx = Fixture()
        hit = coincidence(fx)
        fx.function("k", BASE + 0x40, ENTRY + bytes([0x0F, 0, 0, 0]) + RETW_N,
                    [(3, "entry", "a1, 32"), (3, "ee.unknown", ""), (3, "subx8", "a1, a13, a0")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified"), fails[0])
        self.assertIn("disagrees with objdump at 0x42000043", fails[0])

    def test_stream_that_overlaps_itself_classifies_nothing(self):
        # A branch into the middle of an instruction the stream already holds:
        # one of the two decodes is not code, so the model has broken. Fail closed.
        fx = Fixture()
        hit = coincidence(fx)
        k = BASE + 0x40
        code = ENTRY + beqz_n(k + 3, k + 7) + OR_A10 + RETW_N
        fx.function("k", k, code,
                    [(3, "entry", "a1, 32"), (2, "beqz.n", f"a2, {k + 7:x} <k+0x7>"),
                     (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified"), fails[0])
        self.assertIn("overlaps itself at 0x42000047", fails[0])

    def test_real_call_from_the_allowed_function_passes(self):
        fx = Fixture()
        fx.function("f", BASE, ENTRY + call8(BASE + 3, BARE) + RETW_N,
                    [(3, "entry", "a1, 32"), (3, "call8", f"{BARE:x} <bare>"), (2, "retw.n", "")])
        self.assertEqual(fx.scan(inside=range(BASE, BASE + 8)), ([], 0))


class Boundaries(unittest.TestCase):
    """Review round 1, F1: each pins one comparison that a one-token change
    to the checker would otherwise loosen unnoticed."""

    def test_real_call_straight_after_retw_n_fails_where_neither_decode_lists_it(self):
        # No pad: the call is the first byte past the stream's last
        # instruction. "Strictly inside" must not stretch one byte past it.
        fx = Fixture()
        real = BASE + 5
        fx.function("f", BASE, ENTRY + RETW_N + call8(real, BARE) + RETW_N,
                    [(3, "entry", "a1, 32"), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(real) + " (not inside"), fails[0])

    def test_real_call_straight_after_j_fails_where_neither_decode_lists_it(self):
        fx = Fixture()
        real = BASE + 6
        fx.function("f", BASE, ENTRY + jump(BASE + 3, BASE) + call8(real, BARE) + RETW_N,
                    [(3, "entry", "a1, 32"), (3, "j", f"{BASE:x} <f>")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(real) + " (not inside"), fails[0])

    def test_listing_that_stops_where_the_decoder_falls_through_classifies_nothing(self):
        fx = Fixture()
        hit = coincidence(fx)
        fx.function("k", BASE + 0x40, ENTRY + OR_A10 + RETW_N,
                    [(3, "entry", "a1, 32"), (3, "retw", ""), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified"), fails[0])
        self.assertIn("disagrees with objdump at 0x42000043", fails[0])

    def test_listing_with_another_branch_target_classifies_nothing(self):
        fx = Fixture()
        hit = coincidence(fx)
        k = BASE + 0x40
        fx.function("k", k, ENTRY + beqz_n(k + 3, k + 7) + RETW_N + RETW_N,
                    [(3, "entry", "a1, 32"), (2, "beqz.n", f"a2, {k + 8:x} <k+0x8>"),
                     (2, "retw.n", ""), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified"), fails[0])
        self.assertIn("disagrees with objdump at 0x42000043", fails[0])

    def test_stream_instruction_where_objdump_printed_byte_classifies_nothing(self):
        fx = Fixture()
        hit = coincidence(fx)
        fx.function("k", BASE + 0x40, ENTRY + OR_A10 + RETW_N,
                    [(3, "entry", "a1, 32"), (1, ".byte", "0x0"), (1, ".byte", "0xa0"),
                     (1, ".byte", "0x20"), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified"), fails[0])
        self.assertIn("starts an instruction at 0x42000043, where objdump could not", fails[0])

    def test_byte_rows_outside_the_stream_do_not_count_as_disagreement(self):
        # objdump prints .byte for whatever it cannot decode (data between
        # functions); those rows have no length to compare.
        fx = Fixture()
        coincidence(fx)
        fx.put(BASE + 0x60, bytes([0x0E]))
        fx.listing("lits", BASE + 0x60, [(1, ".byte", "0xe")])
        self.assertEqual(fx.scan(), ([], 1))

    def test_instruction_crossing_the_function_end_is_not_in_the_stream(self):
        # f's symbol is 5 bytes: what follows is not f's, though it decodes.
        fx = Fixture()
        fx.function("f", BASE, ENTRY + host(BASE + 3, BARE) + OR_A10 + RETW_N,
                    [(3, "entry", "a1, 32"), HOST_ROW, (3, "or", "a10, a0, a0"), (2, "retw.n", "")],
                    size=5)
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(BASE + 4) + " (not inside"), fails[0])

    def test_hit_where_another_symbols_listing_starts_an_instruction_fails(self):
        # objdump restarts its sweep at every symbol, so a symbol inside f
        # makes it list an instruction at the hit. A boundary in either decode
        # fails, even strictly inside an instruction both decoders agree on.
        fx = Fixture()
        hit = coincidence(fx)
        fx.listing("lbl", hit, [(3, "call8", f"{BARE:x} <bare>")])
        self.assertEqual(fx.scan(), ([boundary(hit)], 0))

    def test_fall_through_into_a_touching_symbol_is_followed(self):
        # a ends at 5 and b starts there. The stream follows a's fall-through
        # into b, so a decode straddling b's entry shows up as an overlap
        # instead of a silently truncated stream.
        fx = Fixture()
        code = ENTRY + host(BASE + 3, BARE) + bytes(3) + RETW_N
        fx.put(BASE, code)
        fx.syms += [("a", BASE, 5), ("b", BASE + 5, 6)]
        fx.listing("a", BASE, [(3, "entry", "a1, 32"), HOST_ROW])
        fx.listing("b", BASE + 5, [(4, "ee.x", ""), (2, "retw.n", "")])
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertIn("overlaps itself at 0x42000005", fails[0])


class Decoder(unittest.TestCase):
    """The stream decoder against encodings objdump prints in rc8r4."""

    def check(self, raw, pc, want):
        v = raw[0] | raw[1] << 8 | (raw[2] if len(raw) > 2 else 0) << 16
        self.assertEqual(dcl.decode(v, pc), want)

    def test_call8(self):                       # fff5a5 call8 4202dab0 at 4202db55
        self.check(bytes.fromhex("a5f5ff"), 0x4202DB55, (3, 0x4202DAB0, True))

    def test_j(self):                           # ffeac6 j 4037554f at 403755a0
        self.check(bytes.fromhex("c6eaff"), 0x403755A0, (3, 0x4037554F, False))

    def test_beqi(self):                        # 0d0826 beqi a8, -1, 40375a3d at 40375a2c
        self.check(bytes.fromhex("26080d"), 0x40375A2C, (3, 0x40375A3D, True))

    def test_bnez(self):                        # 098a56 bnez a10, 403755a4 at 40375508
        self.check(bytes.fromhex("568a09"), 0x40375508, (3, 0x403755A4, True))

    def test_bnez_backward(self):               # 994056 bnez a0, 40381439 at 40381aa1
        self.check(bytes.fromhex("564099"), 0x40381AA1, (3, 0x40381439, True))

    def test_beq(self):                         # 021397 beq a3, a9, 4209727f at 42097279
        self.check(bytes.fromhex("971302"), 0x42097279, (3, 0x4209727F, True))

    def test_beqz_n(self):                      # 4a8c beqz.n a10, 420e8169 at 420e8161
        self.check(bytes.fromhex("8c4a00"), 0x420E8161, (2, 0x420E8169, True))

    def test_bgeui(self):                       # 2522f6 bgeui a2, 2, 420e81a1 at 420e8178
        self.check(bytes.fromhex("f62225"), 0x420E8178, (3, 0x420E81A1, True))

    def test_loop(self):                        # 128976 loop a9, 40378e8c at 40378e76
        self.check(bytes.fromhex("768912"), 0x40378E76, (3, 0x40378E8C, True))

    def test_bt(self):                          # 3c1876 bt b8, 403752e5 at 403752a5
        self.check(bytes.fromhex("76183c"), 0x403752A5, (3, 0x403752E5, True))

    def test_returns_stop_the_stream(self):
        self.check(bytes.fromhex("1df000"), 0, (2, None, False))       # retw.n
        self.check(bytes.fromhex("900000"), 0, (3, None, False))       # retw
        self.check(bytes.fromhex("a00800"), 0, (3, None, False))       # jx a8
        self.check(bytes.fromhex("000000"), 0, (3, None, False))       # ill

    def test_calls_and_narrow_ops_fall_through(self):
        self.check(bytes.fromhex("e00800"), 0, (3, None, True))        # callx8 a8
        self.check(bytes.fromhex("ad0200"), 0, (2, None, True))        # mov.n a10, a2
        self.check(bytes.fromhex("3df000"), 0, (2, None, True))        # nop.n
        self.check(bytes.fromhex("0f0000"), 0, (4, None, True))        # 32-bit PIE


if __name__ == "__main__":
    unittest.main()
