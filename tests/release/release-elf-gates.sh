#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# Every check a release ELF must pass, in one place (heap trap review round
# 1, sec-M3 / code-M4): tools/release-build.sh runs this and stops on any
# failure, so a check cannot be added to docs/TESTING.md and forgotten here.
#   no-diag-endpoints.sh  no heap walk and no heap-trap self-test; trap linked
#   heaptrap-iram.sh      the alloc-failed hook is cache-safe (rule 44)
#   ota-rollback-hook.sh  the firmware confirms OTA rollback itself (S7a)
#   net-task-flash.sh     network stacks are internal; no network task reaches flash (rule 45)
#   wifi-driver-layout.sh the Wi-Fi driver symbols rule 46 reads are the decoded sizes
# All of them run even after one fails, so one pass shows every problem.
# (dns-clear-locked.sh, rule 42, is a step of its own in release-build.sh.)
# Usage: tests/release/release-elf-gates.sh <AirRadar.ino.elf> <toolchain bin>
set -uo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> <toolchain bin>}"
xbin="${2:?usage: $0 <AirRadar.ino.elf> <toolchain bin>}"
here=$(cd "$(dirname "$0")" && pwd)
[ -r "$elf" ] || { echo "FAIL cannot read $elf"; exit 1; }
failed=()
run() {   # <name> <command...>
  local name=$1; shift
  if "$@"; then :; else failed+=("$name"); fi
}
run no-diag-endpoints  "$here/no-diag-endpoints.sh" "$elf"
run heaptrap-iram      "$here/heaptrap-iram.sh" "$elf" "$xbin"
run ota-rollback-hook  "$here/ota-rollback-hook.sh" "$elf" "$xbin/xtensa-esp32s3-elf-nm"
run net-task-flash     "$here/net-task-flash.sh" "$elf" "$xbin"
run wifi-driver-layout "$here/wifi-driver-layout.sh" "$elf" "$xbin"
if [ ${#failed[@]} -gt 0 ]; then
  echo "FAIL release ELF gate(s) failed: ${failed[*]}"
  exit 1
fi
echo "ok   all release ELF gates passed"
