#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# A release build must not carry the diagnostic heap walk (review S6): its
# diff prints raw heap bytes, which can include freshly saved secrets.
# Nor the heap trap's bench self-test (rule 44, AR_HEAPTRAP_SELFTEST): it
# drives internal RAM to the floor on purpose, about a minute after boot.
# The heap trap itself is release code, so its metric must be present: that
# is the positive control that this is the right kind of image at all.
# Usage: tests/release/no-diag-endpoints.sh <path/to/AirRadar.ino.elf>
# Tested by tests/release/test_no_diag_endpoints.sh.
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf>}"
[ -r "$elf" ] || { echo "FAIL cannot read $elf"; exit 1; }
str=$(strings -a "$elf")
fail=0
hits=$(printf '%s\n' "$str" | grep -E '^/api/heapwalk$|snapshot A taken' | sort -u || true)
if [ -n "$hits" ]; then
  echo "FAIL release build carries the heap walk:"
  echo "$hits"
  fail=1
fi
# The tag, and the self-test's own symbols (review sec-L5): a reworded
# message must not slip the code itself through.
hits=$(printf '%s\n' "$str" | grep -E '\[heap\] selftest|selfTestRun|selfTestLoop' | sort -u || true)
if [ -n "$hits" ]; then
  echo "FAIL release build carries the heap-trap self-test (AR_HEAPTRAP_SELFTEST):"
  echo "$hits"
  fail=1
fi
# A here-string, not a pipe: grep -q stops at the first match, and the writer's
# SIGPIPE would fail the pipeline under pipefail.
if ! grep -q 'airradar_heap_dips_total' <<<"$str"; then
  echo "FAIL the heap trap is not linked (no airradar_heap_dips_total): wrong image?"
  fail=1
fi
[ $fail -eq 0 ] || exit 1
echo "ok   no heap-walk endpoint and no heap-trap self-test in $(basename "$elf"); trap linked"
