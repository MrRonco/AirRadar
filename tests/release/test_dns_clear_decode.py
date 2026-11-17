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
RODATA = 0x3C000000               # .rodata: jump tables and exception tables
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
        self.rodata = bytearray(0x100)
        self.rodata_name = b".rodata"
        self.syms = []                # (name, addr, size)
        self.dsyms = [("__eh_frame", RODATA, 4)]   # data symbols in .rodata: (name, addr, size)
        # Every real image has __eh_frame; here it is just the zero terminator.
        self.blocks = []              # (name, addr, [(addr, nbytes, mnemonic, operands)])
        self.function("bare", BARE, ENTRY + RETW_N,
                      [(3, "entry", "a1, 32"), (2, "retw.n", "")])

    def put(self, addr, data):
        self.text[addr - BASE:addr - BASE + len(data)] = data

    def table(self, addr, *words):
        """A jump table (or any stored address words) in .rodata."""
        self.rodata[addr - RODATA:addr - RODATA + 4 * len(words)] = struct.pack(f"<{len(words)}I", *words)

    def landing_pad(self, func, size, pad, base=None, version=1, aug=b"zPL",
                    lsda_enc=0x00, record64=False, symbol=True):
        """__eh_frame: one CIE and one FDE for [func, func+size) whose LSDA's
        one call-site entry lands at pad (uleb128). With base, the LSDA names
        its landing-pad base (absptr) instead of omitting it. version, aug and
        lsda_enc (the CIE's L encoding: 0x00 absptr, 0x1b pcrel sdata4, ...)
        build what the parser must accept or reject; record64 makes the first
        record 64-bit; symbol=False leaves __eh_frame out of the symbols."""
        cie = (struct.pack("<I", 0) + bytes([version]) + aug + b"\0" + bytes([1, 0x7C, 0]) +
               bytes([6, 0x00]) + struct.pack("<I", 0) + bytes([lsda_enc]))
        cie += bytes(-(len(cie) + 4) % 4)
        lsda = RODATA + 0x80
        fde_off = 4 + len(cie)
        field = RODATA + fde_off + 4 + 4 + 8 + 1          # where the LSDA pointer sits
        pointer = (lsda - field) & 0xFFFFFFFF if lsda_enc & 0x70 == 0x10 else lsda
        fde = (struct.pack("<I", fde_off + 4) + struct.pack("<II", func, size) +
               bytes([4]) + struct.pack("<I", pointer))
        fde += bytes(-(len(fde) + 4) % 4)
        first = 0xFFFFFFFF if record64 else len(cie)
        frame = struct.pack("<I", first) + cie + struct.pack("<I", len(fde)) + fde + bytes(4)
        self.rodata[0:len(frame)] = frame
        self.dsyms = [d for d in self.dsyms if d[0] != "__eh_frame"]
        if symbol:
            self.dsyms.append(("__eh_frame", RODATA, len(frame)))
        start = bytes([0xFF]) if base is None else bytes([0x00]) + struct.pack("<I", base)
        table = bytes([0, 2, pad - (func if base is None else base), 0])   # call site 0+2 -> pad
        lsda = start + bytes([0xFF, 0x01, len(table)]) + table
        self.rodata[0x80:0x80 + len(lsda)] = lsda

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
        strtab, symtab = b"\0", bytes(16)
        for syms, info, shndx in ((self.syms, 0x12, 1), (self.dsyms, 0x11, 2)):   # FUNC, OBJECT
            for name, addr, size in syms:
                symtab += struct.pack("<IIIBBH", len(strtab), addr, size, info, 0, shndx)
                strtab += name.encode() + b"\0"
        shstr = b"\0.text\0.symtab\0.strtab\0.shstrtab\0" + self.rodata_name + b"\0"
        body = [bytes(self.text), bytes(self.rodata), symtab, strtab, shstr]
        offs, at = [], 52
        for b in body:
            offs.append(at)
            at += len(b)
        shoff = at
        sh = [bytes(40),
              struct.pack("<10I", 1, 1, 0x6, BASE, offs[0], len(body[0]), 0, 0, 4, 0),
              struct.pack("<10I", 33, 1, 0x2, RODATA, offs[1], len(body[1]), 0, 0, 4, 0),
              struct.pack("<10I", 7, 2, 0, 0, offs[2], len(body[2]), 4, 1, 4, 16),
              struct.pack("<10I", 15, 3, 0, 0, offs[3], len(body[3]), 0, 0, 1, 0),
              struct.pack("<10I", 23, 3, 0, 0, offs[4], len(body[4]), 0, 0, 1, 0)]
        head = (b"\x7fELF\x01\x01\x01" + bytes(9) +
                struct.pack("<HHIIIIIHHHHHH", 2, 94, 1, BASE, 0, shoff, 0, 52, 0, 0, 40, len(sh), 5))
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


G = BASE + 0x80                   # a noreturn callee


def noreturn_then_pad(fx):
    """Review F2: f is entry; call8 g (g never returns); one pad byte; then a
    real call8 bare at +7 that only an indirect path reaches. The stream
    walks the call's fall-through into the pad and decodes 00 25 0f as one
    instruction, exactly as objdump's sweep does, so the real call sits
    strictly inside an instruction both decoders agree on."""
    fx.function("g", G, ENTRY + RETW_N, [(3, "entry", "a1, 32"), (2, "retw.n", "")])
    code = ENTRY + call8(BASE + 3, G) + bytes([0]) + call8(BASE + 7, BARE) + RETW_N
    fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (3, "call8", f"{G:x} <g>"),
                                  (3, "x1", ""), (3, "x2", "")])
    return BASE + 7


class IndirectEntries(unittest.TestCase):
    """Review round 1, F2: an address the image stores, or an exception
    landing pad, is an entry the stream's direct-branch walk cannot see."""

    def test_real_call_reached_by_a_jump_table_after_a_noreturn_call_fails(self):
        fx = Fixture()
        real = noreturn_then_pad(fx)
        fx.table(RODATA + 0x40, BASE + 3, real)       # two cases: one in step, one not
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(real) + " (inside a reachable instruction, but"), fails[0])

    def test_a_stored_word_into_the_middle_of_the_run_vetoes_a_later_coincidence(self):
        # The table's case lands one byte before the hit's container, inside
        # an instruction of the same straight run: that run may be decoded
        # out of step with what the table reaches.
        fx = Fixture()
        hit = coincidence(fx)
        fx.table(RODATA + 0x40, BASE + 1)
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (inside a reachable instruction, but"), fails[0])
        self.assertIn("the word at 0x3c000040 holds 0x42000001", fails[0])

    def test_a_stored_word_before_a_return_does_not_veto_the_branch_target_after_it(self):
        # f: entry; beqz.n L; or; retw.n; L: the coincidence. The word lands
        # inside the or, but the run ends at retw.n: L is reached by the
        # branch, in step, whatever enters the middle of the or.
        fx = Fixture()
        label = BASE + 10
        code = ENTRY + beqz_n(BASE + 3, label) + OR_A10 + RETW_N + host(label, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code,
                    [(3, "entry", "a1, 32"), (2, "beqz.n", f"a2, {label:x} <f+0xa>"),
                     (3, "or", "a10, a0, a0"), (2, "retw.n", ""), HOST_ROW,
                     (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fx.table(RODATA + 0x40, BASE + 6)
        self.assertEqual(fx.scan(), ([], 1))

    def test_instruction_bytes_that_spell_an_address_do_not_veto(self):
        # k's l8ui and or are, byte for byte, 22 04 00 00 42 20: the word at
        # k+4 reads 0x42000004, inside the coincidence's container. Those
        # bytes are instructions the stream decoded, not stored data.
        fx = Fixture()
        coincidence(fx)
        k = BASE + 0x40
        fx.function("k", k, ENTRY + bytes([0x22, 0x04, 0x00, 0x00, 0x42, 0x20]) + RETW_N,
                    [(3, "entry", "a1, 32"), (3, "l8ui", "a2, a4, 0"), (3, "or", "a4, a2, a0"),
                     (2, "retw.n", "")])
        self.assertEqual(fx.scan(), ([], 1))

    def test_a_stored_word_to_an_instruction_start_does_not_veto(self):
        fx = Fixture()
        coincidence(fx)
        fx.table(RODATA + 0x40, BASE, BASE + 3, BARE)
        self.assertEqual(fx.scan(), ([], 1))

    def test_real_call_at_a_landing_pad_after_a_noreturn_call_fails(self):
        fx = Fixture()
        real = noreturn_then_pad(fx)
        fx.landing_pad(BASE, 14, real)
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(real)), fails[0])

    def test_landing_pads_are_walked_so_a_coincidence_inside_one_is_ignored(self):
        # f: entry; retw.n; then a landing pad holding the coincidence.
        fx = Fixture()
        code = ENTRY + RETW_N + host(BASE + 5, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (2, "retw.n", ""), HOST_ROW,
                                      (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fx.landing_pad(BASE, len(code), BASE + 5)
        self.assertEqual(fx.scan(), ([], 1))

    def test_landing_pad_base_named_in_the_lsda_is_used(self):
        fx = Fixture()
        code = ENTRY + RETW_N + host(BASE + 5, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (2, "retw.n", ""), HOST_ROW,
                                      (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fx.landing_pad(BASE, len(code), BASE + 5, base=BASE + 1)
        self.assertEqual(fx.scan(), ([], 1))

    def test_unreadable_exception_tables_classify_nothing(self):
        fx = Fixture()
        hit = coincidence(fx)
        fx.landing_pad(BASE, 11, BASE + 3)
        fx.rodata[0x82] = 0x0C                          # call-site encoding sdata8: not handled
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified: the exception tables"), fails[0])

    def test_pc_relative_lsda_pointer_lands_on_the_right_pad(self):
        # The toolchain's own CIEs are absptr, but the parser claims pcrel:
        # without the pc-relative step the LSDA pointer is a small offset.
        fx = Fixture()
        code = ENTRY + RETW_N + host(BASE + 5, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (2, "retw.n", ""), HOST_ROW,
                                      (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fx.landing_pad(BASE, len(code), BASE + 5, lsda_enc=0x1B)
        self.assertEqual(fx.scan(), ([], 1))

    def assert_tables_rejected(self, why, **table):
        """Exception tables the parser must refuse: then nothing is ignored."""
        fx = Fixture()
        hit = coincidence(fx)
        fx.landing_pad(BASE, 11, BASE + 3, **table)
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0), fails)
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified: the exception tables"), fails[0])
        self.assertIn(why, fails[0])

    def test_indirect_lsda_pointer_classifies_nothing(self):
        self.assert_tables_rejected("indirect pointer encoding 0x80", lsda_enc=0x80)

    def test_unknown_pointer_application_classifies_nothing(self):
        self.assert_tables_rejected("pointer application 0x30", lsda_enc=0x30)

    def test_64_bit_record_classifies_nothing(self):
        self.assert_tables_rejected("64-bit .eh_frame record", record64=True)

    def test_augmentation_without_z_classifies_nothing(self):
        self.assert_tables_rejected("CIE augmentation 'eh'", aug=b"eh")

    def test_unknown_z_augmentation_letter_classifies_nothing(self):
        self.assert_tables_rejected("CIE augmentation 'zPLX'", aug=b"zPLX")

    def test_cie_version_4_classifies_nothing(self):
        # Version 4 adds address and segment sizes: read as 1 or 3 it would
        # misparse without an error.
        self.assert_tables_rejected("CIE version 4", version=4)

    def test_cie_version_3_is_read(self):
        fx = Fixture()
        code = ENTRY + RETW_N + host(BASE + 5, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (2, "retw.n", ""), HOST_ROW,
                                      (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fx.landing_pad(BASE, len(code), BASE + 5, version=3)
        self.assertEqual(fx.scan(), ([], 1))

    def assert_no_eh_symbol_classifies_nothing(self, fx):
        hit = BASE + 4
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertTrue(fails[0].startswith(boundary(hit) + " (not classified: the image has no "
                                            "__eh_frame symbol"), fails[0])

    def test_no_eh_frame_symbol_classifies_nothing(self):
        # Review round 3, R3-1: real images keep the tables inside
        # .flash.rodata, so without the symbol nothing says where they are,
        # and no section name gives them away either.
        fx = Fixture()
        coincidence(fx)
        fx.dsyms = [d for d in fx.dsyms if d[0] != "__eh_frame"]
        self.assert_no_eh_symbol_classifies_nothing(fx)

    def test_eh_frame_section_without_the_symbol_classifies_nothing(self):
        fx = Fixture()
        coincidence(fx)
        fx.landing_pad(BASE, 11, BASE + 3, symbol=False)
        fx.rodata_name = b".eh_frame"
        self.assert_no_eh_symbol_classifies_nothing(fx)

    def test_unreferenced_code_after_a_noreturn_call_is_the_documented_assumption(self):
        # With no stored address and no landing pad, nothing in the image
        # reaches +7: the stream takes the call's fall-through as code, which
        # is the one assumption xtensa_stream.py states. Pinned so that
        # closing it, or widening it, is a visible change.
        fx = Fixture()
        noreturn_then_pad(fx)
        self.assertEqual(fx.scan(), ([], 1))


    def test_inline_table_inside_the_function_is_the_second_documented_assumption(self):
        # Review round 2, R2-2 (adv2): the same call, named by a table word
        # inside f's own bytes after it. The stream decodes those bytes as
        # instructions, and words inside its own instruction bytes cannot
        # veto (code spells code-range values constantly), so it is ignored.
        fx = Fixture()
        fx.function("g", G, ENTRY + RETW_N, [(3, "entry", "a1, 32"), (2, "retw.n", "")])
        real = BASE + 7
        code = ENTRY + call8(BASE + 3, G) + bytes([0]) + call8(real, BARE) + RETW_N + struct.pack("<I", real)
        fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (3, "call8", f"{G:x} <g>"),
                                      (3, "x1", ""), (3, "x2", ""),
                                      (3, "bnone", f"a0, a0, {BASE + 0x10:x} <f+0x10>"), (3, "y", "")])
        self.assertEqual(fx.scan(), ([], 1))

    def test_an_unaligned_stored_word_vetoes(self):
        # Review rounds 2 and 3 (R2-3, R3-2): every byte offset, not just one.
        for shift in (1, 2, 3):
            with self.subTest(shift=shift):
                fx = Fixture()
                real = noreturn_then_pad(fx)
                fx.table(RODATA + 0x40 + shift, real)
                fails, ignored = fx.scan()
                self.assertEqual((len(fails), ignored), (1, 0))
                self.assertIn(f"the word at {RODATA + 0x40 + shift:#x} holds 0x42000007", fails[0])

    def test_a_stored_word_into_a_later_run_vetoes_that_run(self):
        # f: entry; beqz.n L; or; retw.n; L: the coincidence. L's run is not
        # the image's first, and the word names the hit inside it.
        fx = Fixture()
        label = BASE + 10
        code = ENTRY + beqz_n(BASE + 3, label) + OR_A10 + RETW_N + host(label, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code,
                    [(3, "entry", "a1, 32"), (2, "beqz.n", f"a2, {label:x} <f+0xa>"),
                     (3, "or", "a10, a0, a0"), (2, "retw.n", ""), HOST_ROW,
                     (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fx.table(RODATA + 0x40, label + 1)
        fails, ignored = fx.scan()
        self.assertEqual((len(fails), ignored), (1, 0))
        self.assertIn("the word at 0x3c000040 holds 0x4200000b", fails[0])


class FailDetail(unittest.TestCase):
    """Review round 1, F3: a non-boundary FAIL says where to start decoding."""

    def test_unproven_hit_names_the_nearest_stream_start_its_bytes_and_stored_words(self):
        fx = Fixture()
        code = ENTRY + RETW_N + host(BASE + 5, BARE) + OR_A10 + RETW_N
        fx.function("f", BASE, code, [(3, "entry", "a1, 32"), (2, "retw.n", ""), HOST_ROW,
                                      (3, "or", "a10, a0, a0"), (2, "retw.n", "")])
        fails, _ = fx.scan()
        self.assertEqual(len(fails), 1)
        self.assertIn("[nearest stream start before it 0x42000003; bytes a5 0f 00; stored as a word at: none]", fails[0])

    def test_stored_address_is_named(self):
        fx = Fixture()
        real = noreturn_then_pad(fx)
        fx.table(RODATA + 0x40, real)
        fails, _ = fx.scan()
        self.assertIn("stored as a word at: 0x3c000040]", fails[0])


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
