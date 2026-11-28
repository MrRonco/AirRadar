#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# net-task-flash.sh must FAIL on each fault it claims to catch (rule 27: a
# check that cannot come out wrong is not evidence). Builds a stand-in for
# net/net_tasks.cpp and the six task entries at the ESP32-S3's real addresses
# (fixtures/net_task_flash_fixture.*) once clean and once per planted fault,
# and runs the check on each.
# Usage: tests/release/test_net_task_flash.sh [path/to/toolchain/bin]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
if [ $# -ge 1 ]; then xbin=$1
else
  gccs=("$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin/xtensa-esp32s3-elf-g++)
  xbin=$(dirname "${gccs[0]}")
fi
CXX="$xbin/xtensa-esp32s3-elf-g++"
[ -x "$CXX" ] || { echo "test_net_task_flash: no xtensa toolchain at '$xbin'" >&2; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
fx="$here/fixtures"

build() {   # <name> [-DMUT_x]
  local name=$1; shift
  "$CXX" -O1 -mlongcalls -ffreestanding -nostdlib -fno-exceptions -fno-rtti \
    -fno-asynchronous-unwind-tables -fno-threadsafe-statics \
    -T "$fx/net_task_flash_fixture.ld" -o "$tmp/$name.elf" "$fx/net_task_flash_fixture.cpp" "$@"
}

pass=0; fail=0
expect() {   # <name> <0|1 expected rc> <grep pattern for the reason, or "">
  local name=$1 want=$2 pat=$3 out rc=0
  out=$("$here/net-task-flash.sh" "$tmp/$name.elf" "$xbin" 2>&1) || rc=$?
  if [ "$rc" -ne "$want" ]; then
    echo "FAIL $name: rc $rc, wanted $want"; printf '%s\n' "$out" | sed 's/^/     /'; fail=$((fail + 1)); return
  fi
  if [ -n "$pat" ] && ! grep -q -- "$pat" <<<"$out"; then
    echo "FAIL $name: no '$pat' in the output"; printf '%s\n' "$out" | sed 's/^/     /'; fail=$((fail + 1)); return
  fi
  echo "ok   $name"; pass=$((pass + 1))
}

build good
# Non-vacuity for the switch fault: dispatch() must really compile to a jump
# table here, or MUT_SWITCH would prove nothing.
"$xbin/xtensa-esp32s3-elf-objdump" -d "$tmp/good.elf" |
  awk '/<_Z8dispatchj>:/{f=1;next} /^$/{f=0} f' | grep -q $'\tjx' ||
  { echo "FAIL good: dispatch() has no jx, so the switch fault is not a jump table"; exit 1; }
# The good image also proves the panic path is not walked: feederTaskEntry
# can reach abort(), which calls spi_flash_write().
expect good 0 "mapFetchTaskEntry: .* none touches flash"
expect good 0 "each with stack caps 0x804"
build direct -DMUT_DIRECT;              expect direct 1 "logoTaskEntry reaches spi_flash_write"
build deep -DMUT_DEEP;                  expect deep 1 "feederTaskEntry reaches f_write: f_write .* helperDeep"
build pointer -DMUT_POINTER;            expect pointer 1 "routeTaskEntry reaches nvs_set_u8"
build tablefn -DMUT_TABLE_FN;           expect tablefn 1 "wxTaskEntry reaches esp_partition_read:.*table ar_fixture_ops"
build virtual -DMUT_VIRTUAL;            expect virtual 1 "issTaskEntry reaches nvs_set_u8:.*vtable"
build creator -DMUT_SECOND_CREATOR;     expect creator 1 "also named by: sneaky"
build order -DMUT_TABLE_ORDER;          expect order 1 "ar_net_task_entries holds"
build switch -DMUT_SWITCH;              expect switch 1 "mapFetchTaskEntry reaches nvs_set_u8:.*dispatch"
build rom -DMUT_ROM -Wl,--defsym=Cache_Disable_ICache=0x4000186c
expect rom 1 "mapFetchTaskEntry reaches Cache_Disable_ICache"
build fopen -DMUT_FOPEN;                expect fopen 1 "mapFetchTaskEntry reaches fopen"
build vfs -DMUT_VFS;                    expect vfs 1 "mapFetchTaskEntry reaches esp_vfs_open"
build jx -DMUT_COMPUTED_JX;             expect jx 1 "unresolved indirect jump in computedJump"
build access -DMUT_ACCESS;              expect access 1 "mapFetchTaskEntry reaches access"
build vfsutime -DMUT_VFS_UTIME;         expect vfsutime 1 "mapFetchTaskEntry reaches esp_vfs_utime"
build opiflash -DMUT_OPIFLASH -Wl,--defsym=esp_rom_opiflash_erase_sector=0x40000924
expect opiflash 1 "mapFetchTaskEntry reaches esp_rom_opiflash_erase_sector"
build romtable -DMUT_ROM_TABLE -Wl,--defsym=Cache_Disable_ICache=0x4000186c
expect romtable 1 "mapFetchTaskEntry reaches Cache_Disable_ICache:.*table"
# Two names at one ROM address. The ROM calls it SPI_write_enable; renamed so
# it sorts before the forbidden name under any locale nm sorts with.
build romalias -DMUT_ROM_ALIAS -Wl,--defsym=A_spi_write_enable=0x40000a44 \
  -Wl,--defsym=esp_rom_spiflash_write_enable=0x40000a44
expect romalias 1 "mapFetchTaskEntry reaches esp_rom_spiflash_write_enable"
build rompat -DMUT_ROM_PATTERN -Wl,--defsym=rom_Cache_Suspend_DCache=0x400018b4
expect rompat 1 "mapFetchTaskEntry reaches rom_Cache_Suspend_DCache"
build dfu -DMUT_DFU -Wl,--defsym=dfu_updater_feed=0x400027d8
expect dfu 1 "mapFetchTaskEntry reaches dfu_updater_feed"
build fflush -DMUT_FFLUSH;              expect fflush 1 "mapFetchTaskEntry reaches fflush"
build fwalk -DMUT_FWALK;                expect fwalk 1 "mapFetchTaskEntry reaches _fwalk_sglue"
build sync -DMUT_SYNC;                  expect sync 1 "mapFetchTaskEntry reaches sync"
# v7.3.0 RC10: the stack caps netSpawn() passes must be proved internal.
build capspsram -DMUT_CAPS_SPIRAM;      expect capspsram 1 "stack caps 0x404 (MALLOC_CAP_SPIRAM set)"
build capsany -DMUT_CAPS_ANY;           expect capsany 1 "stack caps 0x4 (not MALLOC_CAP_INTERNAL"
build capsfallback -DMUT_CAPS_FALLBACK; expect capsfallback 1 "stack caps 0x404 (MALLOC_CAP_SPIRAM set)"
build capscomputed -DMUT_CAPS_COMPUTED; expect capscomputed 1 "unproved stack caps"
build createptr -DMUT_CREATE_VIA_POINTER; expect createptr 1 "netSpawn() makes a call 1b cannot resolve"

# nm and the demangler must agree line for line (review round 1, L2): drop
# one demangled line and the check must refuse rather than shift every name.
"$xbin/xtensa-esp32s3-elf-objcopy" --remove-section=.xt.prop --remove-section=.xt.lit \
  "$tmp/good.elf" "$tmp/skew.elf"
"$xbin/xtensa-esp32s3-elf-objdump" -d "$tmp/skew.elf" > "$tmp/skew.dis"
"$xbin/xtensa-esp32s3-elf-nm" -S "$tmp/good.elf" > "$tmp/skew.nm"
awk '{print $NF}' "$tmp/skew.nm" | "$xbin/xtensa-esp32s3-elf-c++filt" | sed '1d' > "$tmp/skew.dem"
rc=0; out=$(python3 -I "$here/net_task_flash.py" "$tmp/skew.dis" "$tmp/skew.nm" "$tmp/skew.dem" \
  "$tmp/good.elf" 2>&1) || rc=$?
if [ "$rc" -eq 1 ] && grep -q "but the demangler" <<<"$out"; then echo "ok   skew"; pass=$((pass + 1))
else echo "FAIL skew: rc $rc"; printf '%s\n' "$out" | sed 's/^/     /'; fail=$((fail + 1)); fi
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
