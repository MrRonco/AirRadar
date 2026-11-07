#!/usr/bin/env bash
# A release build must not carry the diagnostic heap walk (review S6): its
# diff prints raw heap bytes, which can include freshly saved secrets.
# Usage: tests/release/no-diag-endpoints.sh <path/to/AirRadar.ino.elf>
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf>}"
hits=$(strings -a "$elf" | grep -E '^/api/heapwalk$|snapshot A taken' | sort -u || true)
if [ -n "$hits" ]; then
  echo "FAIL release build carries the heap walk:"
  echo "$hits"
  exit 1
fi
echo "ok   no heap-walk endpoint in $(basename "$elf")"
