# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""C++ exception landing pads, read from the image's .eh_frame, for rule 42's
instruction stream (tests/release/xtensa_stream.py).

A landing pad is code the unwinder jumps to: no direct branch reaches it, and
it often sits straight after a call to a function that does not return. The
stream walks every pad as an entry so that a call in one is an instruction
boundary, never the "middle" of whatever the call's fall-through decoded.

The pads live in each function's LSDA (.gcc_except_table), as offsets from
the function's start in its call-site table, so they are never stored as
address words. Only what this toolchain emits is understood: CIE version 1
or 3; CIE augmentation z, P, L, R and S; pointers absptr, uleb128, udata2/4,
sleb128 and sdata2/4, absolute or pc-relative; 32-bit records. Anything else
raises ValueError, and the caller then classifies nothing (fail closed).

The record walk stops at a zero-length terminator and is capped at 1 MiB
(LIMIT): rc8r4's tables are about 87 KB. A larger image raises, so the cap
can only produce a false failure, never a miss; raise LIMIT if one appears.

Fail closed means unreadable tables are caught, not corrupted ones: a table
that still parses gives whatever pads it names.
"""
import struct

OMIT = 0xFF
LIMIT = 1 << 20                     # bytes of .eh_frame records walked at most
_FIXED = {0x0: "<I", 0x2: "<H", 0x3: "<I", 0xA: "<h", 0xB: "<i"}


class _Reader:
    def __init__(self, read):
        self.read = read            # read(address, n) -> n bytes, or ValueError

    def byte(self, at):
        return self.read(at, 1)[0], at + 1

    def leb(self, at, signed):
        value = shift = 0
        while True:
            b, at = self.byte(at)
            value |= (b & 0x7F) << shift
            shift += 7
            if not b & 0x80:
                if signed and b & 0x40:
                    value -= 1 << shift
                return value, at
            if shift > 35:
                raise ValueError(f"LEB128 too long at {at:#x}")

    def pointer(self, at, enc, may_be_indirect=False):
        """(value, next address) for a DW_EH_PE-encoded pointer."""
        fmt, app = enc & 0x0F, enc & 0x70
        if enc & 0x80 and not may_be_indirect:
            raise ValueError(f"indirect pointer encoding {enc:#x} at {at:#x}")
        if fmt in _FIXED:
            n = struct.calcsize(_FIXED[fmt])
            value, nxt = struct.unpack(_FIXED[fmt], self.read(at, n))[0], at + n
        elif fmt in (0x1, 0x9):
            value, nxt = self.leb(at, fmt == 0x9)
        else:
            raise ValueError(f"pointer format {enc:#x} at {at:#x}")
        if app == 0x10:
            value += at
        elif app != 0:
            raise ValueError(f"pointer application {enc:#x} at {at:#x}")
        return value & 0xFFFFFFFF, nxt

    def cie(self, body):
        """{'aug', 'R', 'L'} of the CIE whose body (after the id) starts at body."""
        version, at = self.byte(body)
        if version not in (1, 3):           # 4 adds address and segment sizes
            raise ValueError(f"CIE version {version} at {body:#x}")
        aug = b""
        while True:
            c, at = self.byte(at)
            if not c:
                break
            aug += bytes([c])
        _, at = self.leb(at, False)                     # code alignment
        _, at = self.leb(at, True)                      # data alignment
        _, at = self.byte(at) if version == 1 else self.leb(at, False)
        info = {"aug": aug.decode("ascii", "replace"), "R": 0x00, "L": OMIT}
        if not aug.startswith(b"z"):
            if aug:
                raise ValueError(f"CIE augmentation {info['aug']!r} at {body:#x}")
            return info
        _, at = self.leb(at, False)                     # augmentation data length
        for ch in info["aug"][1:]:
            if ch == "P":
                enc, at = self.byte(at)
                _, at = self.pointer(at, enc, may_be_indirect=True)
            elif ch in "LR":
                info[ch], at = self.byte(at)
            elif ch != "S":
                raise ValueError(f"CIE augmentation {info['aug']!r} at {body:#x}")
        return info

    def call_site_pads(self, lsda, func):
        """Every landing pad in the LSDA at lsda, for the function at func."""
        enc, at = self.byte(lsda)
        base = func
        if enc != OMIT:
            base, at = self.pointer(at, enc)
        enc, at = self.byte(at)
        if enc != OMIT:
            _, at = self.leb(at, False)                 # type table offset
        cs_enc, at = self.byte(at)
        length, at = self.leb(at, False)
        end, pads = at + length, set()
        while at < end:
            _, at = self.pointer(at, cs_enc)            # call site start
            _, at = self.pointer(at, cs_enc)            # call site length
            pad, at = self.pointer(at, cs_enc)
            _, at = self.leb(at, False)                 # action
            if pad:
                pads.add(base + pad)
        return pads


def landing_pads(read, start, limit=LIMIT):
    """Every landing pad named by the .eh_frame that starts at start."""
    r, cies, pads, at = _Reader(read), {}, set(), start
    while at < start + limit:
        length = struct.unpack("<I", read(at, 4))[0]
        if length == 0:
            return pads
        if length == 0xFFFFFFFF:
            raise ValueError(f"64-bit .eh_frame record at {at:#x}")
        cie_ptr, body, nxt = struct.unpack("<I", read(at + 4, 4))[0], at + 8, at + 4 + length
        if cie_ptr == 0:
            cies[at] = r.cie(body)
        else:
            cie = cies.get(at + 4 - cie_ptr)
            if cie is None:
                raise ValueError(f"FDE at {at:#x} names no CIE before it")
            func, p = r.pointer(body, cie["R"])
            _, p = r.pointer(p, cie["R"] & 0x0F)        # range: never pc-relative
            if cie["aug"].startswith("z"):
                _, p = r.leb(p, False)
                if "L" in cie["aug"] and cie["L"] != OMIT:
                    lsda, _ = r.pointer(p, cie["L"])
                    if lsda:
                        pads |= r.call_site_pads(lsda, func)
        at = nxt
    raise ValueError(f".eh_frame at {start:#x} has no terminator within {limit} bytes")
