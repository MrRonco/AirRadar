#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# Rule 45: a network task's stack is in PSRAM, so nothing it can reach may
# disable the cache (FATFS, NVS, esp_partition, OTA, spi_flash). Reads the
# LINKED image (tests/release/net_task_flash.py says exactly what it walks and
# what it cannot see):
#   - only netSpawn() names xTaskCreatePinnedToCoreWithCaps;
#   - ar_net_task_entries holds the six task entries, and netSpawn() loads it;
#   - nothing reachable from any entry is a flash, filesystem or NVS call,
#     ROM functions and raw POSIX/VFS file calls included;
#   - every indirect jump in those closures is resolved (a switch's jump
#     table is walked), or the check fails.
# Tested by tests/release/test_net_task_flash.sh.
# Usage: tests/release/net-task-flash.sh <AirRadar.ino.elf> [toolchain bin dir]
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> [toolchain bin dir]}"
bin="${2:-$(ls -d "$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin \
                  "$HOME"/.arduino15/packages/esp32/tools/esp-x32/*/bin 2>/dev/null | sort -V | tail -1 || true)}"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
objdump="$bin/xtensa-esp32s3-elf-objdump"
objcopy="$bin/xtensa-esp32s3-elf-objcopy"
nm="$bin/xtensa-esp32s3-elf-nm"
filt="$bin/xtensa-esp32s3-elf-c++filt"
[ -f "$elf" ] || { echo "FAIL no ELF at $elf"; exit 1; }
for t in "$objdump" "$objcopy" "$nm" "$filt"; do
  [ -x "$t" ] || { echo "FAIL $(basename "$t") not found (pass the toolchain bin dir)"; exit 1; }
done
command -v python3 >/dev/null || { echo "FAIL python3 not found"; exit 1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# As in dns-clear-locked.sh: without the property tables objdump decodes every
# symbol's range as code.
"$objcopy" --remove-section=.xt.prop --remove-section=.xt.lit "$elf" "$tmp/code.elf" 2>/dev/null ||
  { echo "FAIL objcopy could not read $elf"; exit 1; }
"$objdump" -d "$tmp/code.elf" > "$tmp/code.dis" || { echo "FAIL objdump could not disassemble $elf"; exit 1; }
"$nm" -S "$elf" > "$tmp/nm.txt" || { echo "FAIL nm could not read $elf"; exit 1; }
awk '{print $NF}' "$tmp/nm.txt" | "$filt" > "$tmp/dem.txt"
python3 -I "$here/net_task_flash.py" "$tmp/code.dis" "$tmp/nm.txt" "$tmp/dem.txt" "$elf"
