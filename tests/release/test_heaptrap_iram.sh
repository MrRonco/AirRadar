#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# heaptrap-iram.sh must FAIL on each fault it claims to catch (rule 27: a
# check that cannot come out wrong is not evidence). Builds a stand-in for
# the hook at the ESP32-S3's real addresses (fixtures/heaptrap_iram_fixture.*)
# once clean and once per planted fault, and runs the check on each.
# Usage: tests/release/test_heaptrap_iram.sh [path/to/toolchain/bin]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
if [ $# -ge 1 ]; then xbin=$1
else
  gccs=("$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin/xtensa-esp32s3-elf-gcc)
  xbin=$(dirname "${gccs[0]}")
fi
CC="$xbin/xtensa-esp32s3-elf-gcc"
[ -x "$CC" ] || { echo "test_heaptrap_iram: no xtensa toolchain at '$xbin'" >&2; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
fx="$here/fixtures"

build() {   # <name> [extra source] [-DMUT_x]
  local name=$1; shift
  "$CC" -O1 -mlongcalls -mtext-section-literals -ffreestanding -nostdlib \
    -T "$fx/heaptrap_iram_fixture.ld" -o "$tmp/$name.elf" "$fx/heaptrap_iram_fixture.c" "$@"
}

pass=0; fail=0
expect() {   # <name> <0|1 expected rc> <grep pattern for the reason, or "">
  local name=$1 want=$2 pat=$3 out rc=0
  out=$("$here/heaptrap-iram.sh" "$tmp/$name.elf" "$xbin" 2>&1) || rc=$?
  if [ "$rc" -ne "$want" ]; then
    echo "FAIL $name: rc $rc, wanted $want"; printf '%s\n' "$out" | sed 's/^/     /'; fail=$((fail + 1)); return
  fi
  if [ -n "$pat" ] && ! grep -q -- "$pat" <<<"$out"; then
    echo "FAIL $name: no '$pat' in the output"; printf '%s\n' "$out" | sed 's/^/     /'; fail=$((fail + 1)); return
  fi
  echo "ok   $name"; pass=$((pass + 1))
}

build good
expect good 0 "IRAM-resident"
build literal -DMUT_LITERAL;              expect literal 1 "heapTrapCopyName loads 0x3c.*flash rodata"
build deep -DMUT_FLASH_CALL_DEEP;         expect deep 1 "flash_helper"
build hookflash -DMUT_HOOK_IN_FLASH;      expect hookflash 1 "onAllocFailed is at 0x42.*not IRAM"
build largest -DMUT_LARGEST;              expect largest 1 "heap_caps_get_largest_free_block"
build rawconst -DMUT_RAW_CONST;           expect rawconst 1 "loads 0x3d0a1234"
build wronghook -DMUT_WRONG_HOOK;         expect wronghook 1 "does not load onAllocFailed's address"
build ringodd -DMUT_RING_ODD;             expect ringodd 1 "outside internal DRAM"
build twohooks "$fx/heaptrap_iram_fixture_dup.c"; expect twohooks 1 "more than one definition"
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
