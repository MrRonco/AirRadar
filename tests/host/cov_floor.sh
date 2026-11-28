#!/bin/sh
# cov_floor.sh <file-report> <function-report> -- fail if a covered file or
# a named function is below its line-coverage floor (R3-C5). The reports are
# `llvm-cov report` output: per file, Lines Cover is column 10; with
# -show-functions, per function, Lines Cover is column 7.
# Floors: every logic/ file and the two net/ readers at 80% (CLAUDE.md
# "Testing and review", rule 2), and tracksApplyPending at 80% -- the rest of
# core/tracks.cpp is LVGL-facing selection and drawing, measured but not gated.
set -e
FLOOR=80
bad=0
awk -v f=$FLOOR '
  $1 ~ /\.(cpp|h)$/ { c=$10; sub(/%/,"",c); if (c+0 < f) { printf "  BELOW %d%%: %s %s\n", f, $1, $10; bad=1 } }
  END { exit bad }' "$1" || bad=1
awk -v f=$FLOOR '
  $1 ~ /tracksApplyPending/ { seen=1; c=$7; sub(/%/,"",c); if (c+0 < f) { printf "  BELOW %d%%: tracksApplyPending %s\n", f, $7; bad=1 } }
  END { if (!seen) { print "  tracksApplyPending not in the report"; bad=1 } exit bad }' "$2" || bad=1
if [ $bad -ne 0 ]; then echo "coverage floor: FAIL"; exit 1; fi
echo "coverage floor: every file and tracksApplyPending at or above ${FLOOR}% lines"
