# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Rule 45 on the linked image: read by tests/release/net-task-flash.sh.

No network task may touch flash: no FATFS, NVS, esp_partition, OTA,
wear-levelling or spi_flash call, and nothing that disables the cache. It was
written for RC9's PSRAM stacks, which a cache-off window cannot reach; since
RC10 every network stack is internal again (those stacks wiggled the screen),
and the rule stands on the threading contract instead: loop() owns NVS and
the filesystem, and rule 22's flash writes go through loop()'s gate. Check
1b proves the stacks are internal. This proves it from the release ELF, not
the source, because a library callee is invisible in the source and a stale
object is invisible to the compiler.

Input: objdump -d of the image with the Xtensa property tables removed (so
every symbol's range decodes as code), `nm -S` of the image, the same names
demangled one per line, and the ELF.

1. The only code that names xTaskCreatePinnedToCoreWithCaps -- a direct call
   or a loaded address -- is netSpawn(), so every task created with caps
   starts at an entry of ar_net_task_entries.
   1b. Every call netSpawn() makes to it passes stack caps of exactly
   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT (STACK_CAPS), read from the store to
   the 8th argument's stack slot and proved from straight-line code; an
   unproved word fails (create_calls()).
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
    "spi_flash_", "esp_flash_", "esp_rom_spiflash", "esp_rom_opiflash", "dfu_flash_",
    "bootloader_flash", "esp_partition_",
    "nvs_", "nvs::", "Preferences::", "esp_ota_", "esp_https_ota", "Update", "UpdateClass::",
    "f_", "ff_", "wl_", "esp_vfs_", "vfs_fat_", "fs::", "FFat", "F_Fat::", "esp_spiffs",
    "esp_littlefs", "Cache_Suspend", "Cache_Disable", "cache_hal_suspend", "cache_hal_disable",
    "spi_flash_disable_interrupts_caches", "esp_mmu_map", "mmu_hal_",
)
# Exact names: libc file entry points that end in the VFS table (review
# round 1, M2; round 2, R2-1 added the path-based calls that read a FATFS
# directory with no file open: access, utime, chmod, ...). The whole esp_vfs_
# family is a prefix in FORBIDDEN instead, with its two reviewed exceptions in
# NOT_FORBIDDEN. NOT listed, on purpose: the fd-based read, write, close,
# _read_r, _write_r, _close_r, _fstat_r, _lseek_r, _fcntl_r and fclose, which
# every closure reaches for its sockets and the console (an fd needs a path
# call first, which is listed; an fd opened in loop() and handed to a task is
# the unseen class in the docstring).
FORBIDDEN_EXACT = {
    "_open_r", "open", "fopen", "_fopen_r", "freopen", "opendir", "readdir", "closedir",
    "unlink", "_unlink_r", "link", "_link_r", "rename", "_rename_r", "mkdir", "_mkdir_r",
    "rmdir", "_rmdir_r", "stat", "_stat_r", "lstat", "truncate", "ftruncate", "remove",
    "access", "_access_r", "utime", "_utime_r", "chmod", "_chmod_r", "chdir", "creat",
    "_creat_r", "fsync", "_fsync_r", "statvfs", "realpath",
    # Review round 3, R3-2: stdio's flush-all and sync walk every open FILE,
    # a FATFS one that loop() holds included, and write it through the
    # allowed fd-based esp_vfs_write. No real closure reaches any of them
    # (they reach only _fflush_r, on the stream being printed to). A task
    # that wants its log out uses Serial.flush(), or nothing.
    "fflush", "fcloseall", "_fcloseall_r", "sync", "_fwalk_sglue", "_fwalk_reent", "_fwalk",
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
    # Review round 2, R2-1: the two esp_vfs_ functions every closure reaches.
    # lwIP's select() and its fd_set test, over socket descriptors only; a
    # FATFS fd would first need a path call, which is forbidden.
    "esp_vfs_select": "select() over socket descriptors; no path, no file system",
    "esp_vfs_safe_fd_isset": "an fd_set bit test inside select(); touches no file system",
    # Review round 2: once every alias is read, newlib's fd-based syscalls
    # show their IDF names (_write_r IS esp_vfs_write, one address). Every
    # closure reaches them through stdio (esp_log -> vprintf -> __swrite,
    # __sseek, __sclose, __swhatbuf_r's fstat) and lwIP sockets (fcntl in
    # NetworkClient::connect and start_ssl_client). They act on an fd that
    # already exists; a FATFS fd needs a path call first (open, fopen), which
    # is forbidden. An fd opened in loop() and handed to a task is the
    # docstring's unseen class.
    "esp_vfs_write": "fd-based: console and socket writes; opening a file is what is forbidden",
    "esp_vfs_read": "fd-based: console and socket reads; opening a file is what is forbidden",
    "esp_vfs_close": "fd-based: stdio's and sockets' close; opening a file is what is forbidden",
    "esp_vfs_lseek": "fd-based: stdio's seek on the console; opening a file is what is forbidden",
    "esp_vfs_fstat": "fd-based: stdio's buffer sizing on the console; no path",
    "esp_vfs_fcntl_r": "fd-based: O_NONBLOCK on a socket; no path",
}
# The ROM's first address, where esp32s3.rom.ld PROVIDEs every removed ROM
# function (f_nvds_put, r_flash_init, ... about 90 names) and _heap_end. As a
# STORED or LOADED word it is data, not a function pointer: it is the high
# word of the double 2.0, and libm's PIo2 table holds it. So a table word or
# an l32r literal of exactly this value is not an edge. A direct call to it
# still is, and is judged by its names.
ROM_PLACEHOLDER = 0x40000000
# The S3's internal ROM code (TRM, "Internal ROM 0", I-bus). A sizeless symbol
# outside it is data (EFUSE, SYSTEM, GDMA are register blocks;
# _flash_cache_start is 0) and is never a code edge.
ROM_CODE = (0x40000000, 0x40060000)
# Review round 2, R2-2: a prefix list cannot name every ROM routine that takes
# the cache or the flash away (rom_Cache_Suspend_DCache and
# rom_Cache_Freeze_DCache_Enable matched none). So every name at a ROM code
# address the closure reaches is judged by this pattern too, and one that
# matches must be listed in ROM_REVIEWED with its reason.
# Round 3, R3-1 added dfu (the ROM's USB DFU flash writer, dfu_updater_*) and
# secure_boot (ets_secure_boot_*, which reads and revokes keys in eFuse).
ROM_SUSPECT = re.compile(r"spi|flash|cache|mmu|efuse|opi|dfu|secure_boot", re.IGNORECASE)
# ROM names the closures reach that match ROM_SUSPECT and keep the cache on,
# each checked against esp32s3/rom/cache.h (core 3.3.10). Printed when reached.
ROM_REVIEWED = {
    "Cache_Get_DCache_Line_Size": "returns the line size (16, 32 or 64); reads a register",
    "Cache_Get_ICache_Line_Size": "returns the line size (16, 32 or 64); reads a register",
    "Cache_Invalidate_Addr": "invalidates the lines of one region; the cache stays enabled",
    "Cache_WriteBack_Addr": "writes back the dirty lines of one region; the cache stays enabled",
    "rom_Cache_WriteBack_Addr": "the ROM entry of Cache_WriteBack_Addr, at the same use",
    "Cache_Resume_DCache_Autoload": "resumes the preload Cache_Suspend_DCache_Autoload paused",
}
# Functions whose indirect jump (jx) the check cannot resolve, each with the
# reviewed reason it cannot reach flash. Printed on every run that uses one.
JX_ALLOW = {}
TERMINAL = ("abort", "__assert_func", "esp_system_abort", "panic_abort", "esp_panic_handler",
            "_esp_error_check_failed", "__cxa_throw", "__cxa_rethrow", "std::terminate()",
            "__cxa_pure_virtual", "__stack_chk_fail",
            # newlib's atexit hook, stored by global_stdio_init: the exit path,
            # which never runs in a task (review round 3, R3-2). Its body is
            # _fwalk_sglue, which is forbidden everywhere else.
            "stdio_exit_handler")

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
    sizeless {address: [names]}: ROM functions and other symbols nm gives no
    size, aliases {start: [names]}: every name of a sized function). Every
    name at an address is kept (review round 2, R2-2): which one nm prints
    first is a matter of sort order, not a guarantee."""
    if len(nm_lines) != len(dem_lines):
        # Review round 1, L2: zip() would pair every later name with the wrong
        # address and the check would judge names it never read.
        raise ValueError(f"nm gave {len(nm_lines)} lines but the demangler {len(dem_lines)}")
    funcs, objs, sizeless, aliases = {}, [], {}, {}
    for raw, dem in zip(nm_lines, dem_lines):
        f = raw.split()
        if len(f) == 3:
            name = dem.strip() or f[2]
            sizeless.setdefault(int(f[0], 16), []).append(name)
            continue
        if len(f) != 4:
            continue
        addr, size, typ = int(f[0], 16), int(f[1], 16), f[2]
        name = dem.strip() or f[3]
        if typ in "Aa":
            # An absolute symbol WITH a size: esp32s3.rom.ld gives some ROM
            # functions one (__ashldi3, f_nvds_put). Still ROM: judged by
            # name like the sizeless ones (review round 2, R2-2).
            sizeless.setdefault(addr, []).append(name)
            continue
        if typ in "TtWw" and size:
            aliases.setdefault(addr, []).append(name)
            if addr not in funcs or funcs[addr][0] < size:
                funcs[addr] = (size, name)
        elif typ in "DdRrBbVv" and size:
            objs.append((addr, size, name))
    objs.sort()
    return funcs, objs, sizeless, aliases


class Image:
    """dis: parse_dis(); reach: the set of instruction addresses the
    recursive-descent stream (xtensa_stream.py) proves reachable from some
    function entry, or None to trust the whole listing (fixtures only).
    Only those instructions are read: objdump's linear sweep also decodes
    literal pools and alignment padding, which yields calls that do not exist
    (a first run of this check "found" netCapAsk() jumping to handleRoot())."""

    def __init__(self, dis, funcs, objs, elf, reach=None, sizeless=None, aliases=None):
        self.dis, self.funcs, self.objs, self.elf = dis, funcs, objs, elf
        self.sizeless = sizeless or {}
        self.aliases = aliases or {}
        self.allowed_names = set()          # NOT_FORBIDDEN names a closure reached
        if reach is not None:
            self.dis = {f: [i for i in insns if i[0] in reach] for f, insns in dis.items()}
        self.starts = sorted(set(funcs) | set(dis))
        self.ostarts = [o[0] for o in objs]

    def name(self, a):
        """The name the walk judges a by: a forbidden alias if it has one,
        else an allowed one, else its first (review round 2, R2-2)."""
        names = self.aliases.get(a, []) + self.sizeless.get(a, [])
        for n in names:
            if forbidden(n):
                return n
        for n in names:
            if n in NOT_FORBIDDEN:
                return n
        if a in self.funcs:
            return self.funcs[a][1]
        return names[0] if names else f"0x{a:08x}"

    def in_rom(self, a):
        """A sizeless symbol in ROM code that no sized function contains."""
        return (a in self.sizeless and self.owner(a) is None
                and ROM_CODE[0] <= a < ROM_CODE[1])

    def is_rom(self, a):
        """in_rom(a), as a stored or loaded word: never the placeholder
        address, which as data is the double 2.0."""
        return self.in_rom(a) and a != ROM_PLACEHOLDER

    def rom_suspect(self, a):
        """A name at ROM address a that matches ROM_SUSPECT and is not
        reviewed, else None (review round 2, R2-2)."""
        if not self.in_rom(a):
            return None
        for n in self.sizeless.get(a, []):
            if n in NOT_FORBIDDEN or n in ROM_REVIEWED:
                continue
            if ROM_SUSPECT.search(n):
                return n
        return None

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
        # A ROM function's address in a callback table counts too (review
        # round 2, R2-2: {nop, Cache_Disable_ICache} called by index passed).
        return [w for w in words if w in self.funcs or w in self.dis or self.is_rom(w)]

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
                    if self.is_rom(v):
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


    def computed_calls(self, f):
        """Reached callx sites in f whose register no l32r loaded with a code
        address: a virtual call or a stored callback (review round 2, R2-4).
        Their targets are walked only when the closure loads them elsewhere."""
        insns = self.dis.get(f, [])
        n = 0
        for i, (_, mn, ops) in enumerate(insns):
            if not mn.startswith("callx"):
                continue
            reg = ops.split(",")[0].strip()
            kind = "unresolved"
            for _, pm, pops in reversed(insns[max(0, i - JX_WINDOW):i]):
                args = [a.strip() for a in pops.split(",")] if pops else []
                if not args or args[0] != reg or not writes_first(pm):
                    continue
                if pm == "l32r":
                    m = LIT.search(pops)
                    v = int(m.group(1), 16) if m else None
                    if v is not None and (self.owner(v) is not None or self.is_rom(v)):
                        kind = "loaded"
                break
            n += kind != "loaded"
        return n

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


# Rule 45 (v7.3.0 RC10): every network stack is internal RAM. The caps word
# netSpawn() passes as xTaskCreatePinnedToCoreWithCaps()'s 8th argument --
# under call8 the second outgoing stack word, a1+4 -- must be exactly this:
# MALLOC_CAP_INTERNAL (1 << 11) | MALLOC_CAP_8BIT (1 << 2). Not merely "no
# SPIRAM bit": caps without INTERNAL (MALLOC_CAP_8BIT alone, or 0) let
# heap_caps_malloc() return PSRAM, which is the default the check must shut.
STACK_CAPS = 0x804
CAP_SPIRAM = 0x400                       # MALLOC_CAP_SPIRAM (1 << 10)
CAPS_SLOT = ("a1", "4")                  # s32i <reg>, a1, 4 before the call
CONTROL = CALLS + ("callx0", "callx4", "callx8", "callx12", "j", "jx", "ret", "retw")


def _branch_target(mn, ops):
    """The target of a branch, jump or loop instruction, or None."""
    if not (mn.startswith(("b", "loop")) or mn == "j") or mn.startswith("break"):
        return None
    last = ops.split(",")[-1].strip() if ops else ""
    m = TGT.match(last)
    return int(m.group(1), 16) if m else None


def _const(insns, i, reg, lo):
    """The constant reg holds just before insns[i], proved from insns[lo:i]
    alone (straight-line code), or None. Only movi, addi/addmi of a proved
    value, l32r of a literal, and register copies are followed; any other
    write to reg is not a proof."""
    for j in range(i - 1, lo - 1, -1):
        _, mn, ops = insns[j]
        args = [a.strip() for a in ops.split(",")] if ops else []
        if not args or args[0] != reg or not writes_first(mn):
            continue
        try:
            if mn == "movi" and len(args) == 2:
                return int(args[1], 0) & 0xFFFFFFFF
            if mn in ("addi", "addmi") and len(args) == 3:
                base = _const(insns, j, args[1], lo)
                return None if base is None else (base + int(args[2], 0)) & 0xFFFFFFFF
        except ValueError:
            return None
        if mn == "l32r":
            m = LIT.search(ops)
            return int(m.group(1), 16) if m else None
        if mn == "mov" and len(args) == 2:
            return _const(insns, j, args[1], lo)
        if mn == "or" and len(args) == 3 and args[1] == args[2]:
            return _const(insns, j, args[1], lo)
        return None
    return None


def create_calls(img, f, create):
    """[(call address, caps or None, why)] for every call from f to create.
    The caps must be proved from the straight-line run that ends at the call:
    after the previous control transfer, with no branch in the function
    landing inside it. Anything else is unproved, and fails."""
    insns = img.dis.get(f, [])
    targets = {t for _, mn, ops in insns for t in [_branch_target(mn, ops)] if t is not None}
    out = []
    for i, (addr, mn, ops) in enumerate(insns):
        callee = None
        if mn in CALLS:
            m = TGT.match(ops)
            callee = int(m.group(1), 16) if m else None
        elif mn.startswith("callx"):
            reg = ops.split(",")[0].strip()
            callee = _const(insns, i, reg, max(0, i - JX_WINDOW))
        if callee != create:
            continue
        lo = i
        while lo > 0 and insns[lo - 1][1] not in CONTROL and _branch_target(*insns[lo - 1][1:]) is None:
            lo -= 1
        if any(insns[lo][0] < t <= addr for t in targets):
            out.append((addr, None, "a branch lands between the caps store and the call"))
            continue
        caps, why = None, "no store to the caps argument (a1+4) before the call"
        for j in range(i - 1, lo - 1, -1):
            _, smn, sops = insns[j]
            sargs = [a.strip() for a in sops.split(",")] if sops else []
            if smn == "s32i" and len(sargs) == 3 and tuple(sargs[1:]) == CAPS_SLOT:
                caps = _const(insns, j, sargs[0], lo)
                why = "" if caps is not None else f"{sargs[0]} is not a proved constant"
                break
        out.append((addr, caps, why))
    return out


def create_refs(img, f, create):
    """(references, jumps, unresolved) inside f (security review round 1,
    L-1). references: instructions that name create -- a direct call or jump
    to it, or an l32r of its address; jumps: those that are a j (a tail call,
    which 1b cannot see the arguments of); unresolved: addresses of callx
    sites whose target is not proved to be a function. Every create in f must
    be a call 1b proved, so main() fails unless the references equal the
    proved calls and nothing is unresolved."""
    insns = img.dis.get(f, [])
    refs, jumps, unresolved = 0, 0, []
    for i, (addr, mn, ops) in enumerate(insns):
        if mn in CALLS or mn == "j":
            m = TGT.match(ops)
            if m and int(m.group(1), 16) == create:
                refs += 1
                jumps += mn == "j"
        elif mn == "l32r":
            m = LIT.search(ops)
            if m and int(m.group(1), 16) == create:
                refs += 1
        elif mn.startswith("callx"):
            reg = ops.split(",")[0].strip()
            t = _const(insns, i, reg, max(0, i - JX_WINDOW))
            if t is None or (img.owner(t) is None and not img.is_rom(t)):
                unresolved.append(addr)
    return refs, jumps, unresolved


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
            if n in NOT_FORBIDDEN or n in ROM_REVIEWED:
                img.allowed_names.add(n)
            bad = n if forbidden(n) else img.rom_suspect(c)
            if bad:
                path, x = [], c
                while parent[x] is not None:
                    p, h = parent[x]
                    path.append(f"{img.name(x)} [{h}]")
                    x = p
                path.append(img.name(entry))
                hits.append((bad, " <- ".join(path)))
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


def resolve_jumps(elf, lines, dis, funcs, objs, sizeless, entries, aliases=None):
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
        img = Image(dis, funcs, objs, elf, reach=set(stream.insns), sizeless=sizeless,
                    aliases=aliases)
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
        funcs, objs, sizeless, aliases = parse_nm(nm_lines, dem_lines)
    except ValueError as e:
        print(f"FAIL {e}")
        return 1
    elf = Elf(elf_path)
    pre = Image(dis, funcs, objs, elf, sizeless=sizeless, aliases=aliases)
    entry_addrs = [a[0] for a in (find(pre, e) for e in ENTRIES) if len(a) == 1]
    img, res = resolve_jumps(elf, lines, dis, funcs, objs, sizeless, entry_addrs, aliases)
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
        # 1b. what it asks for: internal RAM, every time (v7.3.0 RC10)
        calls = create_calls(img, spawn[0], create[0])
        if not calls:
            fails.append(f"no call from netSpawn() to {CREATE} could be read")
        for at, caps, why in calls:
            if caps is None:
                fails.append(f"netSpawn() calls {CREATE} at 0x{at:08x} with unproved stack caps: {why}")
            elif caps != STACK_CAPS:
                what = "MALLOC_CAP_SPIRAM set" if caps & CAP_SPIRAM else "not MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT"
                fails.append(f"netSpawn() calls {CREATE} at 0x{at:08x} with stack caps 0x{caps:x} ({what})")
        # Round 1, L-1: no create may hide from 1b. Each proved call accounts
        # for one reference (its l32r, or the direct call itself); a tail
        # jump, an address loaded far from its call, or a call through a
        # register nobody proved is a create 1b did not read.
        refs, jumps, unresolved = create_refs(img, spawn[0], create[0])
        for at in unresolved:
            fails.append(f"netSpawn() makes a call 1b cannot resolve at 0x{at:08x}: "
                         f"it may be a {CREATE} whose caps were not read")
        if jumps:
            fails.append(f"netSpawn() tail-jumps to {CREATE} {jumps} time(s): caps not readable")
        if refs != len(calls):
            fails.append(f"netSpawn() names {CREATE} {refs} time(s) but 1b proved {len(calls)} call(s)")
        if calls and all(c == STACK_CAPS for _, c, _ in calls) and not unresolved \
                and not jumps and refs == len(calls):
            print(f"ok   netSpawn() calls {CREATE} {len(calls)} time(s), each with stack caps "
                  f"0x{STACK_CAPS:x} (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)")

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
        reached, hits = closure(img, a)
        for name, path in hits:
            fails.append(f"{e} reaches {name}: {path}")
        if not hits:
            print(f"ok   {e}: {len(reached)} function(s) reachable, none touches flash, a filesystem or NVS")
        # Not a pass or fail: a number that changing in review is worth a look.
        cx = sum(img.computed_calls(f) for f in reached)
        print(f"note {e}: {cx} computed indirect call(s) (callx of a register no l32r loaded "
              "with a function); a callback stored outside the closure is not walked")

    for n in sorted(img.allowed_names):
        print(f"note {n} is reached and allowed: {NOT_FORBIDDEN.get(n) or ROM_REVIEWED[n]}")
    for f in fails:
        print(f"FAIL {f}")
    return 1 if fails else 0


if __name__ == "__main__":
    if len(sys.argv) != 5:
        print("usage: net_task_flash.py <code.dis> <nm.txt> <nm-demangled.txt> <elf>")
        sys.exit(2)
    sys.exit(main(*sys.argv[1:]))
