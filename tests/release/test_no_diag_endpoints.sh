#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# no-diag-endpoints.sh against synthetic images (rules 18 and 27: a checker
# that has never been seen to fail proves nothing). Each case is a small file
# holding the strings a real ELF would; the real release and self-test ELFs
# are checked by hand in the release flow (docs/TESTING.md, rule 44 row).
#   tests/release/test_no_diag_endpoints.sh
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
CHECK="$HERE/no-diag-endpoints.sh"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
fails=0
expect() {   # <ok|FAIL> <name> <strings...>
  local want=$1 name=$2; shift 2
  printf '%s\0' "$@" > "$W/$name.elf"
  local out rc
  out=$("$CHECK" "$W/$name.elf" 2>&1); rc=$?
  if { [ "$want" = ok ] && [ $rc -eq 0 ]; } || { [ "$want" = FAIL ] && [ $rc -ne 0 ]; }; then
    echo "ok   $name: $want"
  else
    echo "FAIL $name: wanted $want, got rc $rc: $out"; fails=$((fails + 1))
  fi
}
METRIC='airradar_heap_dips_total %lu'
expect ok   release        "$METRIC" '/api/state' '[heap] alloc failed: %lu B'
expect FAIL selftest       "$METRIC" '[heap] selftest: start, free %lu, target below %lu'
expect FAIL heapwalk       "$METRIC" '/api/heapwalk'
expect FAIL heapwalk-text  "$METRIC" '[diag] snapshot A taken'
expect FAIL no-trap        '/api/state'
# A real ELF's strings run to megabytes, with the metric early: the checker
# once piped them into grep -q, whose early exit SIGPIPEd the writer and,
# under pipefail, reported the trap as missing from an image that had it.
big=(); for i in $(seq 1 20000); do big+=("filler string number $i for a large image"); done
expect ok   large-release  "$METRIC" "${big[@]}"
# sec-L3: the trap's metric is present, so only the two faults can fail it.
expect FAIL both           "$METRIC" '/api/heapwalk' '[heap] selftest: done'
# sec-L5: the self-test's code without its tag (a reworded message, or the
# tag string folded away) is still the self-test: its symbol names it.
expect FAIL selftest-sym   "$METRIC" '_ZL11selfTestRunPcj'
expect FAIL selftest-loop  "$METRIC" '_ZL12selfTestLoopmPcj'
expect ok   self-word      "$METRIC" 'runs a self test at boot'
"$CHECK" "$W/does-not-exist.elf" >/dev/null 2>&1 && { echo "FAIL missing file passed"; fails=$((fails + 1)); } \
  || echo "ok   missing file: FAIL"
[ $fails -eq 0 ] && echo "ok   no-diag-endpoints.sh: all cases" || { echo "FAIL $fails case(s)"; exit 1; }
