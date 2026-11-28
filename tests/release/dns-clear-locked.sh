#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# The core's DNS cache clear must run under the TCPIP core lock (CLAUDE.md
# rule 42). arduino-esp32 3.3.10's NetworkManager::hostByName() calls lwIP's
# dns_clear_cache() from the calling task whenever the IP state changed, with
# no LOCK_TCPIP_CORE(); a lookup still in flight then reaches udp_remove()
# off the lwIP thread and the prebuilt libraries' thread-safety check reboots
# the panel. build_opt.h redirects that call to ar_dns_clear_cache_locked()
# (net/dns_lock.cpp), which takes the lock.
#
# This reads the LINKED image, so it also catches what no compile-time check
# can: a Network library object left over from a build without the redirect
# (arduino-cli does not recompile a library when build_opt.h changes). It
# proves, from the disassembly (tests/release/dns_clear_locked.py):
#   - hostByName() calls ar_dns_clear_cache_locked() and resolves through
#     ar_lwip_getaddrinfo_counted();
#   - only ar_dns_clear_cache_bare() refers to dns_clear_cache, only the
#     wrapper refers to the bare helper, and nothing calls the helper directly
#     (a call/j byte pattern is ignored only when it lies inside a real
#     instruction of the reachable stream, under the one assumption
#     tests/release/xtensa_stream.py states; the count is printed);
#   - the wrapper calls coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare);
#   - ar_core_lock_ops holds the four port functions in order, and each makes
#     exactly the lwIP port calls it stands for (the holder and initialised
#     queries, LOCK_TCPIP_CORE(), UNLOCK_TCPIP_CORE()).
# coreLockRun() itself is host-tested (tests/host/test_core_lock.cpp).
#
# Usage: tests/release/dns-clear-locked.sh <AirRadar.ino.elf> [toolchain bin dir]
# The toolchain defaults to the newest esp-x32 under Arduino15; pass the one
# the build used (release-build.sh does) when several are installed.
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> [toolchain bin dir]}"
bin="${2:-$(ls -d "$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin \
                  "$HOME"/.arduino15/packages/esp32/tools/esp-x32/*/bin 2>/dev/null | sort -V | tail -1 || true)}"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
objdump="$bin/xtensa-esp32s3-elf-objdump"
objcopy="$bin/xtensa-esp32s3-elf-objcopy"
nm="$bin/xtensa-esp32s3-elf-nm"
[ -f "$elf" ] || { echo "FAIL no ELF at $elf"; exit 1; }
[ -x "$objdump" ] && [ -x "$objcopy" ] && [ -x "$nm" ] ||
  { echo "FAIL xtensa objdump/objcopy/nm not found (pass the toolchain bin dir)"; exit 1; }
command -v python3 >/dev/null || { echo "FAIL python3 not found"; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# The checker's own fixtures first (well under a second): a checker that has
# never been seen to fail proves nothing (rules 18 and 27).
python3 -I "$here/test_dns_clear_decode.py" > "$tmp/selftest.out" 2>&1 || {
  echo "FAIL the checker's fixture tests fail (tests/release/test_dns_clear_decode.py):"
  tail -20 "$tmp/selftest.out" | sed 's/^/     /'; exit 1; }
# Xtensa objdump decodes only what the .xt.prop tables mark as code, and in the
# linked image they do not cover the sketch's or the libraries' functions: those
# print as data words. Without the tables it decodes every symbol's range as code.
"$objcopy" --remove-section=.xt.prop --remove-section=.xt.lit "$elf" "$tmp/code.elf" 2>/dev/null ||
  { echo "FAIL objcopy could not read $elf"; exit 1; }
"$objdump" -d "$tmp/code.elf" > "$tmp/code.dis" || { echo "FAIL objdump could not disassemble $elf"; exit 1; }
"$nm" -S "$elf" > "$tmp/nm.txt" || { echo "FAIL nm could not read $elf"; exit 1; }
python3 -I "$here/dns_clear_locked.py" "$tmp/code.dis" "$tmp/nm.txt" "$elf"
