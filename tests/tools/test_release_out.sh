#!/usr/bin/env bash
# Tests for tools/release-build.sh --out (review R2-S8). The script used to
# `rm -rf "$OUT"` on whatever --out named, so `--out .` or `--out ~` deleted
# the working directory or home. Every case here runs in a temp dir and needs
# no toolchain: refusals happen before anything else, and an accepted --out
# is recognised by the script getting as far as the arduino-cli check, which
# a PATH without arduino-cli makes fail on purpose.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
fails=0
ok()  { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
SAFE_PATH=/usr/bin:/bin           # no arduino-cli: an accepted --out stops there
run() { (cd "$T/cwd" && env PATH="$SAFE_PATH" bash "$ROOT/tools/release-build.sh" "$@") >"$T/out" 2>&1; }

refused() {   # name, then --out argument; the target must survive untouched
  local name="$1" target="$2" before after
  before=$(cd "$T" && find . -path ./out -prune -o -print | sort | shasum)
  if run --out "$target"; then bad "$name (exit 0)"; return; fi
  grep -q "arduino-cli not found" "$T/out" && { bad "$name (accepted)"; return; }
  after=$(cd "$T" && find . -path ./out -prune -o -print | sort | shasum)
  [ "$before" = "$after" ] && ok "$name" || bad "$name (files changed)"
}
accepted() {  # name, then --out argument
  local name="$1" target="$2"
  run --out "$target"
  grep -q "arduino-cli not found" "$T/out" && ok "$name" || bad "$name: $(head -2 "$T/out")"
}

mkdir -p "$T/cwd/src" "$T/home/.config" "$T/prev" "$T/onefile"
echo keep > "$T/cwd/src/main.c"
echo keep > "$T/home/.config/settings"
echo keep > "$T/onefile/notes.txt"
echo file > "$T/plain"
touch "$T/prev/.airradar-release" "$T/prev/airradar-ota.bin"

refused  "refuses --out . (the working directory)"      .
refused  "refuses a directory with files of its own"     "$T/home"
refused  "refuses a directory holding one stray file"    "$T/onefile"
refused  "refuses a path that is a file"                 "$T/plain"
refused  "refuses /"                                     /
refused  "refuses the checkout itself"                   "$ROOT"
accepted "accepts a directory that does not exist yet"   "$T/new/release"
accepted "accepts a new path written with .."           "$T/cwd/src/../../prev/../new2"
mkdir -p "$T/empty"
accepted "accepts an existing empty directory"           "$T/empty"
accepted "accepts its own previous output"               "$T/prev"

# Every case above stops at the arduino-cli check, so bash never reaches the
# rest of the script: a syntax error after the compile step would pass them
# all and surface only in a real release run, after minutes of compiling.
for f in tools/release-build.sh tests/release/dns-clear-locked.sh; do
  bash -n "$ROOT/$f" 2>"$T/out" && ok "$f parses" || bad "$f does not parse: $(head -1 "$T/out")"
done

[ $fails -eq 0 ] && echo "release-out: all checks passed" || echo "release-out: $fails check(s) failed"
exit $((fails > 0))
