# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Rule 45 on the linked image: read by tests/release/net-task-flash.sh.

A network task's stack is in PSRAM, so nothing it runs may disable the cache:
no FATFS, NVS, esp_partition, OTA, wear-levelling or spi_flash call. This
proves it from the release ELF, not the source, because a library callee is
invisible in the source and a stale object is invisible to the compiler.

Input: objdump -d of the image with the Xtensa property tables removed (so
every symbol's range decodes as code), `nm -S` of the image, the same names
demangled one per line, and the ELF.

1. The only code that names xTaskCreatePinnedToCoreWithCaps -- a direct call
   or a loaded address -- is netSpawn(), so every task created with caps
   starts at an entry of ar_net_task_entries.
2. netSpawn() loads ar_net_task_entries, and the table holds exactly the six
   entry functions, in NetKind order.
3. From each entry, everything it can reach is walked: every direct call
   (call0/4/8/12) and tail jump to another function; every function whose
   address a reached function loads with l32r (a callback, or a callx
   target); every function a loaded vtable holds (a virtual call on an object
   the closure constructs: the constructor loads its vtable); and every
   function pointer stored in a named data object whose address a reached
   function loads (a table of callbacks), one level deep.
   No reached function may be named like a flash, filesystem or NVS
   operation (FORBIDDEN). The first path to each one found is printed.

   A ROM function (an absolute, sizeless symbol from esp32s3.rom.ld, such as
   Cache_Disable_ICache or esp_rom_spiflash_write) has no code in the image,
   so it is judged by its name alone (review round 1, M1). Raw POSIX and VFS
   file entry points (fopen, open, esp_vfs_open, ...) are forbidden by exact
   name: they end in a table filled at run time, so the walk can never reach
   FATFS behind them (M2).
4. Every indirect jump (jx) in the closure is resolved, or the check fails
   (review round 1, H1): the stream walks only what direct branches reach,
   and a switch's case bodies are reached through a jump table. A jx whose
   register was loaded by l32r with a code address is a long tail call (that
   l32r is already an edge). One whose register was loaded by l32i is a
   jump-table dispatch: the tables are the words, at each data literal the
   function loads, that point back into the function; they become roots of
   the stream, which is rebuilt until nothing new is reached. Anything else
   fails, unless JX_ALLOW names the function with a reviewed reason.

Not walked, on purpose: the abort and panic paths (TERMINAL), which end the
program on any stack. Not seen: a virtual call on an object constructed
outside the closure (Serial, the WiFi singleton: their vtables are loaded by
global constructors), a function pointer reached through two levels of data,
an indirect CALL (callx) whose target is neither loaded in the closure nor in
a loaded vtable or table, or a task created by another API with a PSRAM
buffer (xTaskCreateStatic*: today only the scheduler, the timer task and mDNS
call it, all with internal stacks). docs/TESTING.md lists the manual proof.
"""
import bisect
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dns_clear_locked import Elf, functions  # noqa: E402
from xtensa_stream import Stream  # noqa: E402

ENTRIES = ("feederTaskEntry", "routeTaskEntry", "wxTaskEntry", "issTaskEntry",
           "logoTaskEntry", "mapFetchTaskEntry")
TABLE = "ar_net_task_entries"
CREATE = "xTaskCreatePinnedToCoreWithCaps"
SPAWN = "netSpawn("                      # demangled prefix: netSpawn(NetKind, void*, unsigned long)
# Demangled-name prefixes of anything that writes, erases or reads flash
# outside the cache, mounts or uses a filesystem, or uses NVS.
FORBIDDEN = (
    "spi_flash_", "esp_flash_", "esp_rom_spiflash", "bootloader_flash", "esp_partition_",
    "nvs_", "nvs::", "Preferences::", "esp_ota_", "esp_https_ota", "Update", "UpdateClass::",
    "f_", "ff_", "wl_", "esp_vfs_fat", "vfs_fat_", "fs::", "FFat", "F_Fat::", "esp_spiffs",
    "esp_littlefs", "Cache_Suspend", "Cache_Disable", "cache_hal_suspend", "cache_hal_disable",
    "spi_flash_disable_interrupts_caches", "esp_mmu_map", "mmu_hal_",
)
# Exact names: file entry points that end in the VFS table (review round 1,
# M2). Not the prefix esp_vfs_, which would also match esp_vfs_select, which
# sockets use legitimately.
FORBIDDEN_EXACT = {
    "esp_vfs_open", "esp_vfs_write", "esp_vfs_read", "esp_vfs_close", "esp_vfs_stat",
    "esp_vfs_unlink", "esp_vfs_rename", "esp_vfs_mkdir", "esp_vfs_opendir", "esp_vfs_link",
    "_open_r", "open", "fopen", "_fopen_r", "freopen", "opendir", "unlink", "_unlink_r",
    "rename", "_rename_r", "mkdir", "rmdir", "stat", "_stat_r", "truncate", "remove",
}
# Exact names under a forbidden prefix that are not flash operations, each
# with its reason. Printed when a closure reaches one.
NOT_FORBIDDEN = {
    # ROM (esp32s3/rom/cache.h): suspends only the D-cache's automatic
    # PRELOAD around a write-back; the CPU keeps reading external memory
    # through the cache, unlike Cache_Suspend_DCache. Reached from
    # Cache_WriteBack_Addr <- esp_cache_msync, which the AES DMA uses to sync
    # a PSRAM buffer, so every TLS closure reaches it.
    "Cache_Suspend_DCache_Autoload": "suspends the D-cache preload only; the cache stays on",
    "Cache_Suspend_ICache_Autoload": "suspends the I-cache preload only; the cache stays on",
}
# Functions whose indirect jump (jx) the check cannot resolve, each with the
# reviewed reason it cannot reach flash. Printed on every run that uses one.
JX_ALLOW = {}
TERMINAL = ("abort", "__assert_func", "esp_system_abort", "panic_abort", "esp_panic_handler",
            "_esp_error_check_failed", "__cxa_throw", "__cxa_rethrow", "std::terminate()",
            "__cxa_pure_virtual", "__stack_chk_fail")

HEAD = re.compile(r"^([0-9a-f]+) <(.+)>:$")
INSN = re.compile(r"^\s*([0-9a-f]+):\t[0-9a-f ]+?\s*\t(\S+)\s*(.*)$")
LIT = re.compile(r"\(([0-9a-f]+)(?: <[^>]+>)?\)\s*$")
TGT = re.compile(r"^([0-9a-f]+)\b")
CALLS = ("call0", "call4", "call8", "call12")


def parse_dis(lines):
    """{start: [(addr, mnemonic, operands)]} per objdump function head."""
    out, cur = {}, None
    for line in lines:
        m = HEAD.match(line)
        if m:
            cur = out.setdefault(int(m.group(1), 16), [])
            continue
        if cur is None:
            continue
        m = INSN.match(line)
        if m:
            mn = m.group(2)
            cur.append((int(m.group(1), 16), mn[:-2] if mn.endswith(".n") else mn,
                        m.group(3).strip()))
    return out


def parse_nm(nm_lines, dem_lines):
    """(functions {start: (size, name)}, objects [(start, size, name)] sorted,
    sizeless {address: name}: ROM functions and other symbols nm gives no size)."""
    if len(nm_lines) != len(dem_lines):
        # Review round 1, L2: zip() would pair every later name with the wrong
        # address and the check would judge names it never read.
        raise ValueError(f"nm gave {len(nm_lines)} lines but the demangler {len(dem_lines)}")
    funcs, objs, sizeless = {}, [], {}
    for raw, dem in zip(nm_lines, dem_lines):
        f = raw.split()
        if len(f) == 3:
            name = dem.strip() or f[2]
            sizeless.setdefault(int(f[0], 16), name)
            continue
        if len(f) != 4:
            continue
        addr, size, typ = int(f[0], 16), int(f[1], 16), f[2]
        name = dem.strip() or f[3]
        if typ in "TtWw" and size:
            if addr not in funcs or funcs[addr][0] < size:
                funcs[addr] = (size, name)
        elif typ in "DdRrBbVv" and size:
            objs.append((addr, size, name))
    objs.sort()
    return funcs, objs, sizeless


class Image:
    """dis: parse_dis(); reach: the set of instruction addresses the
    recursive-descent stream (xtensa_stream.py) proves reachable from some
    function entry, or None to trust the whole listing (fixtures only).
    Only those instructions are read: objdump's linear sweep also decodes
    literal pools and alignment padding, which yields calls that do not exist
    (a first run of this check "found" netCapAsk() jumping to handleRoot())."""

    def __init__(self, dis, funcs, objs, elf, reach=None, sizeless=None):
        self.dis, self.funcs, self.objs, self.elf = dis, funcs, objs, elf
        self.sizeless = sizeless or {}
        self.allowed_names = set()          # NOT_FORBIDDEN names a closure reached
        if reach is not None:
            self.dis = {f: [i for i in insns if i[0] in reach] for f, insns in dis.items()}
        self.starts = sorted(set(funcs) | set(dis))
        self.ostarts = [o[0] for o in objs]

    def name(self, a):
        if a in self.funcs:
            return self.funcs[a][1]
        return self.sizeless.get(a, f"0x{a:08x}")

    def end(self, f):
        if f in self.funcs:
            return f + self.funcs[f][0]
        insns = self.dis.get(f)
        return insns[-1][0] + 1 if insns else f

    def owner(self, a):
        """Start of the function containing a, or None."""
        i = bisect.bisect_right(self.starts, a) - 1
        if i < 0:
            return None
        s = self.starts[i]
        size = self.funcs[s][0] if s in self.funcs else None
        if size is None:
            insns = self.dis.get(s)
            if not insns:
                return None
            return s if a <= insns[-1][0] else None
        return s if a < s + size else None

    def obj_at(self, v):
        i = bisect.bisect_right(self.ostarts, v) - 1
        if i >= 0:
            s, size, name = self.objs[i]
            if v < s + size:
                return self.objs[i]
        return None

    def fn_words(self, obj):
        s, size, _ = obj
        try:
            words = self.elf.words(s, size // 4)
        except Exception:
            return []
        return [w for w in words if w in self.funcs or w in self.dis]

    def edges(self, f):
        """(callee, how) for everything function f can hand control to."""
        out = []
        for addr, mn, ops in self.dis.get(f, []):
            if mn in CALLS or mn == "j":
                m = TGT.match(ops)
                if not m:
                    continue
                t = int(m.group(1), 16)
                o = self.owner(t)
                if o is None:
                    if t in self.sizeless:         # a ROM function (review M1)
                        out.append((t, mn))
                    continue
                if mn == "j" and o == f:
                    continue
                out.append((o, mn))
            elif mn == "l32r":
                m = LIT.search(ops)
                if not m:
                    continue
                v = int(m.group(1), 16)
                if v in self.funcs or v in self.dis:
                    out.append((v, "address"))
                    continue
                obj = self.obj_at(v)
                if obj is None:
                    if v in self.sizeless and self.owner(v) is None:
                        out.append((v, "address"))  # a ROM function's address
                    continue
                how = "vtable" if obj[2].startswith("vtable for ") else f"table {obj[2]}"
                for w in self.fn_words(obj):
                    out.append((w, how))
        return out

    def callers_of(self, target):
        """Starts of the functions that call, jump to or load target."""
        out = set()
        for f, insns in self.dis.items():
            for _, mn, ops in insns:
                m = TGT.match(ops) if (mn in CALLS or mn == "j") else (LIT.search(ops) if mn == "l32r" else None)
                if m and int(m.group(1), 16) == target:
                    out.add(f)
        return out


    def jumps(self, f):
        """[(jx address, kind, detail)] for every reached jx in f. kind is
        "tail" (detail: the code address), "table" (detail: the targets) or
        "unresolved" (detail: why)."""
        insns = self.dis.get(f, [])
        out = []
        for i, (addr, mn, ops) in enumerate(insns):
            if mn != "jx":
                continue
            reg = ops.split(",")[0].strip()
            out.append((addr,) + self._resolve(f, insns, i, reg))
        return out

    def _resolve(self, f, insns, i, reg):
        for addr, mn, ops in reversed(insns[max(0, i - JX_WINDOW):i]):
            args = [a.strip() for a in ops.split(",")] if ops else []
            if not args or args[0] != reg or not writes_first(mn):
                continue
            if mn == "l32r":
                m = LIT.search(ops)
                v = int(m.group(1), 16) if m else None
                if v is not None and (self.owner(v) is not None or v in self.sizeless):
                    return "tail", v
                return "unresolved", f"{reg} loaded with a literal that is not code"
            if mn == "l32i":
                targets = self.tables(f)
                if targets:
                    return "table", targets
                return "unresolved", "a table load, but no table pointing into the function"
            return "unresolved", f"{reg} computed by {mn} {ops}"
        return "unresolved", f"no write to {reg} in the {JX_WINDOW} instructions before it"

    def tables(self, f):
        """Every code address inside f held by a run of words at a data
        literal f loads: its jump tables' targets."""
        lo, hi, out = f, self.end(f), set()
        for _, mn, ops in self.dis.get(f, []):
            if mn != "l32r":
                continue
            m = LIT.search(ops)
            if not m:
                continue
            v = int(m.group(1), 16)
            if self.owner(v) is not None:
                continue                    # code, not a table
            for k in range(TABLE_MAX):
                try:
                    w = self.elf.words(v + 4 * k, 1)
                except Exception:
                    w = []
                if not w or not lo <= w[0] < hi:
                    break
                out.add(w[0])
        return out


JX_WINDOW = 16          # instructions searched back from a jx for its register
TABLE_MAX = 1024        # words read from one jump table at most


STORES = ("s8i", "s16i", "s32i", "s32c1i", "s32e", "s32nb", "ssi", "ssip", "ssx", "ssxu")
NO_WRITE = ("j", "call", "ret", "memw", "nop", "wsr", "wur", "isync", "dsync", "esync",
            "rsync", "extw", "loop", "ill", "wer")


def writes_first(mn):
    """Does this instruction write its first operand? Erring towards yes: a
    write the search stops at fails closed as "computed", while a write it
    stepped over could pair the jx with an older, unrelated load."""
    if mn.startswith(STORES) or mn.startswith("b"):    # stores; branches and break
        return False
    return not mn.startswith(NO_WRITE)


def forbidden(name):
    if name in NOT_FORBIDDEN:
        return False
    return name in FORBIDDEN_EXACT or any(name.startswith(p) for p in FORBIDDEN)


def terminal(name):
    return any(name == t or name.startswith(t + "(") for t in TERMINAL)


def walk(img, entry):
    """(reached count, [(forbidden name, path)])."""
    parent, hits = closure(img, entry)
    return len(parent), hits


def closure(img, entry):
    """({reached function: (parent, how) or None}, [(forbidden name, path)])."""
    parent, todo, hits = {entry: None}, [entry], []
    while todo:
        f = todo.pop()
        for c, how in img.edges(f):
            if c in parent:
                continue
            parent[c] = (f, how)
            n = img.name(c)
            if n in NOT_FORBIDDEN:
                img.allowed_names.add(n)
            if forbidden(n):
                path, x = [], c
                while parent[x] is not None:
                    p, h = parent[x]
                    path.append(f"{img.name(x)} [{h}]")
                    x = p
                path.append(img.name(entry))
                hits.append((n, " <- ".join(path)))
                continue
            if terminal(n):
                continue
            todo.append(c)
    return parent, hits


def build_stream(elf, listing_fn, roots):
    """The reachable stream with every landing pad and every extra root."""
    listing = {i[0]: i[1:] for insns in listing_fn.values() for i in insns if i}
    pads, broken = elf.landing_pads()
    data = [(addr, elf.data[off:off + size]) for _, _, _, addr, off, size in elf.loaded()]
    return Stream(elf.code(), elf.function_ranges(), listing, roots=set(pads) | set(roots),
                  data=data, broken=broken)


def resolve_jumps(elf, lines, dis, funcs, objs, sizeless, entries):
    """(img, unresolved [(function, jx address, why)], allowed [(function, reason)])
    after rebuilding the stream with every jump-table target found in the
    entries' closures until nothing new appears; or (None, why) when the
    stream cannot be built."""
    listing_fn = functions(lines)
    roots = set()
    for _ in range(16):
        stream = build_stream(elf, listing_fn, roots)
        if stream.broken:
            return None, stream.broken
        img = Image(dis, funcs, objs, elf, reach=set(stream.insns), sizeless=sizeless)
        reached = set()
        for a in entries:
            reached |= set(closure(img, a)[0])
        new, unresolved, allowed = set(), [], []
        for f in sorted(reached):
            for at, kind, detail in img.jumps(f):
                if kind == "table":
                    new |= detail
                elif kind == "unresolved":
                    n = img.name(f)
                    if n in JX_ALLOW:
                        allowed.append((n, JX_ALLOW[n]))
                    else:
                        unresolved.append((n, at, detail))
        if new <= roots:
            return img, (unresolved, sorted(set(allowed)))
        roots |= new
    return None, "the jump-table roots did not converge in 16 rebuilds"


def find(img, name, prefix=False):
    return [a for a, (_, n) in img.funcs.items() if (n.startswith(name) if prefix else n == name)]


def main(dis_path, nm_path, dem_path, elf_path):
    with open(dis_path) as f:
        lines = f.read().splitlines()
    dis = parse_dis(lines)
    with open(nm_path) as f:
        nm_lines = f.read().splitlines()
    with open(dem_path) as f:
        dem_lines = f.read().splitlines()
    try:
        funcs, objs, sizeless = parse_nm(nm_lines, dem_lines)
    except ValueError as e:
        print(f"FAIL {e}")
        return 1
    elf = Elf(elf_path)
    pre = Image(dis, funcs, objs, elf, sizeless=sizeless)
    entry_addrs = [a[0] for a in (find(pre, e) for e in ENTRIES) if len(a) == 1]
    img, res = resolve_jumps(elf, lines, dis, funcs, objs, sizeless, entry_addrs)
    if img is None:
        # Fail closed: without a proven stream every garbage decode would
        # count, and a clean result could not be told from a blind one.
        print(f"FAIL the instruction stream could not be rebuilt: {res}")
        return 1
    unresolved, allowed = res
    fails = []
    for n, at, why in unresolved:
        fails.append(f"unresolved indirect jump in {n} at 0x{at:08x} ({why}): "
                     "its targets are not walked")
    for n, reason in allowed:
        print(f"note {n}: indirect jump not resolved, allowed: {reason}")

    # 1. who creates a task with caps
    create = find(img, CREATE)
    spawn = find(img, SPAWN, prefix=True)
    if len(create) != 1:
        fails.append(f"{CREATE} found {len(create)} time(s) in the image")
    if len(spawn) != 1:
        fails.append(f"netSpawn() found {len(spawn)} time(s) in the image")
    if len(create) == 1 and len(spawn) == 1:
        who = img.callers_of(create[0])
        others = sorted(img.name(w) for w in who if w != spawn[0])
        if spawn[0] not in who:
            fails.append(f"netSpawn() does not call {CREATE}")
        if others:
            fails.append(f"{CREATE} is also named by: {', '.join(others)}")
        if not others and spawn[0] in who:
            print(f"ok   only netSpawn() names {CREATE}")

    # 2. the entry table
    tab = [o for o in objs if o[2] == TABLE]
    entries = []
    for e in ENTRIES:
        a = find(img, e)
        if len(a) != 1:
            fails.append(f"{e} found {len(a)} time(s) in the image")
        entries.append(a[0] if len(a) == 1 else None)
    if len(tab) != 1:
        fails.append(f"{TABLE} found {len(tab)} time(s) in the image")
    elif None not in entries:
        words = elf.words(tab[0][0], tab[0][1] // 4)
        if words != entries:
            fails.append(f"{TABLE} holds {[img.name(w) for w in words]}, not {list(ENTRIES)}")
        elif len(spawn) == 1:
            if spawn[0] not in img.callers_of(tab[0][0]):
                fails.append(f"netSpawn() does not load {TABLE}")
            else:
                print(f"ok   {TABLE} holds the six entries in NetKind order; netSpawn() loads it")

    # 3. the closures
    for e, a in zip(ENTRIES, entries):
        if a is None:
            continue
        n, hits = walk(img, a)
        for name, path in hits:
            fails.append(f"{e} reaches {name}: {path}")
        if not hits:
            print(f"ok   {e}: {n} function(s) reachable, none touches flash, a filesystem or NVS")

    for n in sorted(img.allowed_names):
        print(f"note {n} is reached and allowed: {NOT_FORBIDDEN[n]}")
    for f in fails:
        print(f"FAIL {f}")
    return 1 if fails else 0


if __name__ == "__main__":
    if len(sys.argv) != 5:
        print("usage: net_task_flash.py <code.dis> <nm.txt> <nm-demangled.txt> <elf>")
        sys.exit(2)
    sys.exit(main(*sys.argv[1:]))
