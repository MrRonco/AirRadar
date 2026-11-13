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
# can: a Network library object left over from a build without the redirect.
# A reference is a call, or an l32r of a literal holding the address. Passes
# only if
#   - ar_dns_clear_cache_locked() and ar_dns_clear_cache_bare() are linked,
#   - nothing but ar_dns_clear_cache_bare() references dns_clear_cache (or
#     ar_dns_clear_cache_locked() itself, should the compiler ever inline the
#     bare call into it),
#   - nothing but ar_dns_clear_cache_locked() references
#     ar_dns_clear_cache_bare(), and
#   - NetworkManager::hostByName() references ar_dns_clear_cache_locked() and
#     not dns_clear_cache.
#
# Usage: tests/release/dns-clear-locked.sh <AirRadar.ino.elf> [toolchain bin dir]
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> [toolchain bin dir]}"
bin="${2:-$(ls -d "$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin \
                  "$HOME"/.arduino15/packages/esp32/tools/esp-x32/*/bin 2>/dev/null | sort -V | tail -1 || true)}"
objdump="$bin/xtensa-esp32s3-elf-objdump"
objcopy="$bin/xtensa-esp32s3-elf-objcopy"
[ -f "$elf" ] || { echo "FAIL no ELF at $elf"; exit 1; }
[ -x "$objdump" ] && [ -x "$objcopy" ] || { echo "FAIL xtensa objdump/objcopy not found (pass the toolchain bin dir)"; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Xtensa objdump decodes only what the .xt.prop tables mark as code, and in the
# linked image they do not cover the sketch's or the libraries' functions: those
# print as data words. Without the tables it decodes every symbol's range as code.
"$objcopy" --remove-section=.xt.prop --remove-section=.xt.lit "$elf" "$tmp/code.elf" 2>/dev/null ||
  { echo "FAIL objcopy could not read $elf"; exit 1; }
"$objdump" -d "$tmp/code.elf" > "$tmp/code.dis" || { echo "FAIL objdump could not disassemble $elf"; exit 1; }

WRAP=ar_dns_clear_cache_locked
BARE=ar_dns_clear_cache_bare
HOST=_ZN14NetworkManager10hostByNameEPKcR9IPAddress
# A line names a call target as "<sym>" and an l32r's literal as "(addr <sym>)";
# "<sym+0x..>" is a branch inside a function, not a reference to it.
awk -v wrap="$WRAP" -v bare="$BARE" -v host="$HOST" '
  function name(f) { return f == host ? "NetworkManager::hostByName()" : f "()" }
  /^[0-9a-f]+ <.*>:$/ { fn = $2; sub(/^</, "", fn); sub(/>:$/, "", fn); seen[fn] = 1; next }
  /<dns_clear_cache>/           { clr[fn]++ }
  /<ar_dns_clear_cache_bare>/   { viaBare[fn]++ }
  /<ar_dns_clear_cache_locked>/ { viaWrap[fn]++ }
  END {
    bad = 0
    if (!(wrap in seen)) { print "FAIL " wrap "() is not linked"; bad = 1 }
    if (!(bare in seen)) { print "FAIL " bare "() is not linked"; bad = 1 }
    if (!(host in seen)) { print "FAIL NetworkManager::hostByName() is not in the image"; bad = 1 }
    for (f in clr) if (f != bare && f != wrap) {
      printf "FAIL %s references dns_clear_cache %d time(s) outside the core lock\n", name(f), clr[f]; bad = 1
    }
    for (f in viaBare) if (f != wrap) {
      printf "FAIL %s references %s() %d time(s): only %s() may\n", name(f), bare, viaBare[f], wrap; bad = 1
    }
    if (!(bare in clr) && !(wrap in clr)) { print "FAIL nothing in the wrapper calls dns_clear_cache"; bad = 1 }
    if ((bare in seen) && !(wrap in viaBare) && !(wrap in clr)) { print "FAIL " wrap "() does not reach " bare "()"; bad = 1 }
    if ((host in seen) && !(host in viaWrap)) { print "FAIL NetworkManager::hostByName() does not call " wrap "()"; bad = 1 }
    if (bad) exit 1
    print "ok   dns_clear_cache is reached only through " wrap "(), and hostByName() calls it"
  }' "$tmp/code.dis"
