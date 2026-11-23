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
# The good image also proves the panic path is not walked: feederTaskEntry
# can reach abort(), which calls spi_flash_write().
expect good 0 "mapFetchTaskEntry: .* none touches flash"
build direct -DMUT_DIRECT;              expect direct 1 "logoTaskEntry reaches spi_flash_write"
build deep -DMUT_DEEP;                  expect deep 1 "feederTaskEntry reaches f_write: f_write .* helperDeep"
build pointer -DMUT_POINTER;            expect pointer 1 "routeTaskEntry reaches nvs_set_u8"
build tablefn -DMUT_TABLE_FN;           expect tablefn 1 "wxTaskEntry reaches esp_partition_read:.*table ar_fixture_ops"
build virtual -DMUT_VIRTUAL;            expect virtual 1 "issTaskEntry reaches nvs_set_u8:.*vtable"
build creator -DMUT_SECOND_CREATOR;     expect creator 1 "also named by: sneaky"
build order -DMUT_TABLE_ORDER;          expect order 1 "ar_net_task_entries holds"
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
