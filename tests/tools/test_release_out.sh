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

# --build-path (round-3 review N1). arduino-cli --clean empties the directory
# it is given, so --build-path gets the same rule as --out: absent, empty, or
# carrying the script's own marker. The default path is the script's own.
bp_refused() {   # name, then --build-path argument (and optionally --out)
  local name="$1" target="$2" out="${3:-$T/bp-out}" before after
  before=$(cd "$T" && find . -path ./out -prune -o -print | sort | shasum)
  if run --out "$out" --build-path "$target"; then bad "$name (exit 0)"; return; fi
  grep -q "arduino-cli not found" "$T/out" && { bad "$name (accepted)"; return; }
  grep -q -- "--build-path" "$T/out" || { bad "$name (refused, but not for --build-path: $(head -1 "$T/out"))"; return; }
  after=$(cd "$T" && find . -path ./out -prune -o -print | sort | shasum)
  [ "$before" = "$after" ] && ok "$name" || bad "$name (files changed)"
}
bp_accepted() {  # name, then --build-path argument
  run --out "$T/bp-out" --build-path "$2"
  grep -q "arduino-cli not found" "$T/out" && ok "$1" || bad "$1: $(head -2 "$T/out")"
}
mkdir -p "$T/bp-empty" "$T/bp-prev/arduino/sketch" "$T/bp-link-target"
touch "$T/bp-prev/.airradar-build" "$T/bp-prev/arduino/sketch/x.o" "$T/bp-prev/arduino/build.options.json"
ln -s "$T/bp-link-target" "$T/bp-link"
# Round-3 re-check (R3-1 security, R3-2 code): the marker only proves the top
# folder; --clean empties arduino/ inside it, so that is checked too. A
# planted symlink there would empty its target, and a forged marker beside
# a real arduino/ folder would cost whatever that folder held.
mkdir -p "$T/bp-armlink" "$T/bp-armlink-target" "$T/bp-forged/arduino" "$T/bp-armfile" "$T/bp-armempty/arduino"
touch "$T/bp-armlink/.airradar-build" "$T/bp-armlink-target/keep.txt"
ln -s "$T/bp-armlink-target" "$T/bp-armlink/arduino"
touch "$T/bp-forged/.airradar-build" "$T/bp-forged/arduino/notes.txt"
touch "$T/bp-armfile/.airradar-build" "$T/bp-armfile/arduino"
touch "$T/bp-armempty/.airradar-build"
bp_refused  "--build-path: refuses a directory with files of its own"  "$T/home"
bp_refused  "--build-path: refuses one holding a single stray file"    "$T/onefile"
bp_refused  "--build-path: refuses . (the working directory)"          .
bp_refused  "--build-path: refuses the checkout itself"                "$ROOT"
bp_refused  "--build-path: refuses /"                                  /
bp_refused  "--build-path: refuses a path that is a file"              "$T/plain"
bp_refused  "--build-path: refuses a symlink"                          "$T/bp-link"
bp_refused  "--build-path: refuses the same directory as --out"        "$T/bp-same" "$T/bp-same"
bp_refused  "--build-path: refuses a directory inside --out"           "$T/bp-o/obj" "$T/bp-o"
bp_refused  "--build-path: refuses a directory holding --out"          "$T/bp-h" "$T/bp-h/rel"
bp_refused  "--build-path: refuses a marked one whose arduino/ is a symlink"  "$T/bp-armlink"
bp_refused  "--build-path: refuses a marked one whose arduino/ arduino-cli did not write" "$T/bp-forged"
bp_refused  "--build-path: refuses a marked one whose arduino/ is a file"    "$T/bp-armfile"
bp_accepted "--build-path: accepts a marked one with an empty arduino/"      "$T/bp-armempty"
bp_accepted "--build-path: accepts a directory that does not exist yet" "$T/bp-new/obj"
bp_accepted "--build-path: accepts an existing empty directory"        "$T/bp-empty"
bp_accepted "--build-path: accepts its own previous build path"        "$T/bp-prev"

# Review N4: the core-lock step reads the toolchain from arduino-cli. When that
# call fails the script must say so, not stop silently under pipefail. Runs the
# step's own lines (from the comment above them to XBIN=${XBIN%/}) with an
# arduino-cli that fails.
mkdir -p "$T/fakebin"
printf '#!/bin/sh\necho "Error: no such board" >&2\nexit 1\n' > "$T/fakebin/arduino-cli"
chmod +x "$T/fakebin/arduino-cli"
{ echo 'set -euo pipefail'
  echo 'die() { echo "release-build: $*" >&2; exit 1; }'
  echo 'FQBN=x; SKETCH=y'
  sed -n '/^# The disassembler from the toolchain this build used/,/^XBIN=\${XBIN%\/}/p' "$ROOT/tools/release-build.sh"
  echo 'echo "no error: reached the end"'
} > "$T/xbin.sh"
env PATH="$T/fakebin:$SAFE_PATH" bash "$T/xbin.sh" > "$T/out" 2>&1
if grep -q "^release-build: .*arduino-cli" "$T/out"; then ok "a failing arduino-cli --show-properties is reported"
else bad "a failing arduino-cli --show-properties is not reported: $(head -1 "$T/out")"; fi

# Round-3 re-check R3-L2: the ELF check proves the wrapper calls coreLockRun,
# not what coreLockRun decides; only the host suite tests that. The release must
# run it and refuse to go on unless it ran and passed. These run the step's own
# lines (from its "---- host tests" banner to the next banner) with the REAL
# make against a fixture tests/host/Makefile whose two "suites" print what the
# real ones do. Round-4 re-check R4-M1: make obeys MAKEFLAGS from the
# environment, and with MAKEFLAGS=i a failing suite exited 0, with MAKEFLAGS=n
# nothing ran at all, and the step only looked at the exit status.
hostfix() {   # variant -> fixture repo at $T/hf-<variant>
  local d="$T/hf-$1" m="411 tests, 0 failed checks" c="44 tests, 0 failed checks" mrc=0
  case "$1" in
    fail)     m="411 tests, 13 failed checks"; mrc=1 ;;
    onesum)   c="" ;;
    zero)     m="0 tests, 0 failed checks"; c="0 tests, 0 failed checks" ;;
    hidden)   m="411 tests, 0 failed checks"; c="44 tests, 2 failed checks
44 tests, 0 failed checks" ;;
  esac
  mkdir -p "$d/tests/host"
  printf '#!/bin/sh\n[ -n "%s" ] && printf "%%s\\n" "%s"\nexit %s\n' "$m" "$m" "$mrc" > "$d/tests/host/run_main"
  printf '#!/bin/sh\n[ -n "%s" ] && printf "%%s\\n" "%s"\nexit 0\n' "$c" "$c" > "$d/tests/host/run_core"
  chmod +x "$d/tests/host/run_main" "$d/tests/host/run_core"
  printf 'test:\n\t./run_main\n\t./run_core\n' > "$d/tests/host/Makefile"
}
hoststep() {   # variant, then VAR=value pairs for the environment -> $T/out, rc
  local v="$1"; shift
  hostfix "$v"
  { echo 'set -euo pipefail'
    echo 'die() { echo "release-build: $*" >&2; exit 1; }'
    echo 'step() { echo "== $*"; }'
    echo "REPO='$T/hf-$v'"
    awk '/^# ---- host tests/{p=1; print; next} p && /^# ---- /{exit} p' "$ROOT/tools/release-build.sh"
    echo 'echo "reached the end"'
  } > "$T/host.sh"
  env PATH="$SAFE_PATH" "$@" bash "$T/host.sh" > "$T/out" 2>&1
}
host_refused() {   # name, variant, env...
  local name="$1"; shift
  if hoststep "$@"; then bad "$name (the release went on: $(grep -m1 'failed checks' "$T/out"))"
  elif grep -q '^release-build: .*host' "$T/out"; then ok "$name"
  else bad "$name (stopped, but not by the host step: $(tail -1 "$T/out"))"; fi
}
if ! grep -q '^# ---- host tests' "$ROOT/tools/release-build.sh"; then
  bad "release-build.sh has no host-test step"
else
  host_refused "host suite: a failing suite stops the release"                fail
  host_refused "host suite: a failing suite stops it under MAKEFLAGS=i"       fail MAKEFLAGS=i
  host_refused "host suite: a failing suite stops it under MAKEFLAGS=-i"      fail MAKEFLAGS=-i
  host_refused "host suite: MAKEFLAGS=n (nothing runs) stops it"              fail MAKEFLAGS=n
  host_refused "host suite: MFLAGS=-n stops it"                               fail MFLAGS=-n
  # MAKEFLAGS=n must be neutralised, not merely refused: the suite really runs.
  hoststep pass MAKEFLAGS=n && grep -q 'reached the end' "$T/out" && [ "$(grep -c ' 0 failed checks' "$T/out")" -eq 2 ] &&
    ok "host suite: under MAKEFLAGS=n the suite still really runs" ||
    bad "host suite: under MAKEFLAGS=n the suite did not run: $(tail -1 "$T/out")"
  host_refused "host suite: a missing summary line stops it"                  onesum
  host_refused "host suite: zero tests run stops it"                          zero
  host_refused "host suite: a failed summary beside a clean one stops it"     hidden
  hoststep pass && grep -q 'reached the end' "$T/out" && ok "host suite: a passing suite lets the release go on" ||
    bad "host suite: a passing suite stops the release: $(tail -1 "$T/out")"
fi

# Review round 1 of the heap trap, sec-M3 / code-M4: the release runs every
# ELF gate (no-diag-endpoints, heaptrap-iram, ota-rollback-hook) through
# tests/release/release-elf-gates.sh and stops on any failure; and it refuses
# a build_opt.h that would compile a bench-only image. These run each step's
# own lines (banner to next banner) against fixtures.
gatestep() {   # <gates rc> -> $T/out, rc
  local d="$T/gf-$1"
  mkdir -p "$d/tests/release"
  printf '#!/bin/sh
echo "gate ran on $1 with $2"
exit %s
' "$1" > "$d/tests/release/release-elf-gates.sh"
  chmod +x "$d/tests/release/release-elf-gates.sh"
  { echo 'set -euo pipefail'
    echo 'die() { echo "release-build: $*" >&2; exit 1; }'
    echo 'step() { echo "== $*"; }'
    echo "REPO='$d'; ELF=/x.elf; XBIN=/xbin"
    awk '/^# ---- release ELF gates/{p=1; print; next} p && /^# ---- /{exit} p' "$ROOT/tools/release-build.sh"
    echo 'echo "reached the end"'
  } > "$T/gates.sh"
  env PATH="$SAFE_PATH" bash "$T/gates.sh" > "$T/out" 2>&1
}
if ! grep -q '^# ---- release ELF gates' "$ROOT/tools/release-build.sh"; then
  bad "release-build.sh has no release ELF gates step"
else
  if gatestep 1; then bad "ELF gates: a failing gate let the release go on"
  elif grep -q '^release-build: .*gate' "$T/out"; then ok "ELF gates: a failing gate stops the release"
  else bad "ELF gates: stopped, but not by the gate step: $(tail -1 "$T/out")"; fi
  gatestep 0 && grep -q 'gate ran on /x.elf with /xbin' "$T/out" && grep -q 'reached the end' "$T/out" &&
    ok "ELF gates: passing gates let the release go on" ||
    bad "ELF gates: passing gates stopped the release: $(tail -1 "$T/out")"
fi
optstep() {   # <build_opt.h contents> -> $T/out, rc
  mkdir -p "$T/of"; printf '%s\n' "$1" > "$T/of/build_opt.h"
  { echo 'set -euo pipefail'
    echo 'die() { echo "release-build: $*" >&2; exit 1; }'
    echo 'step() { echo "== $*"; }'
    echo "SKETCH='$T/of'"
    awk '/^# ---- build options/{p=1; print; next} p && /^# ---- /{exit} p' "$ROOT/tools/release-build.sh"
    echo 'echo "reached the end"'
  } > "$T/opt.sh"
  env PATH="$SAFE_PATH" bash "$T/opt.sh" > "$T/out" 2>&1
}
opt_refused() {   # name, contents
  if optstep "$2"; then bad "$1 (the release went on)"
  elif grep -q '^release-build: .*build_opt.h' "$T/out"; then ok "$1"
  else bad "$1 (stopped, but not by the build-options step: $(tail -1 "$T/out"))"; fi
}
if ! grep -q '^# ---- build options' "$ROOT/tools/release-build.sh"; then
  bad "release-build.sh has no build-options step"
else
  opt_refused "build_opt.h: -DAR_HEAPTRAP_SELFTEST=1 is refused"  $'-DUPDATE_SIGN\n-DAR_HEAPTRAP_SELFTEST=1'
  opt_refused "build_opt.h: -DAR_HEAPTRAP_SELFTEST is refused"    '-DAR_HEAPTRAP_SELFTEST'
  opt_refused "build_opt.h: -DAR_DIAG is refused"                 $'-DAR_DIAG\n-DUPDATE_SIGN'
  opt_refused "build_opt.h: -D AR_DIAG=1 (spaced) is refused"     '-D AR_DIAG=1'
  optstep $'-DUPDATE_SIGN\n-Ddns_clear_cache=ar_dns_clear_cache_locked' && grep -q 'reached the end' "$T/out" &&
    ok "build_opt.h: the release redirects are accepted" ||
    bad "build_opt.h: the release redirects were refused: $(tail -1 "$T/out")"
fi

# Every case above stops at the arduino-cli check, so bash never reaches the
# rest of the script: a syntax error after the compile step would pass them
# all and surface only in a real release run, after minutes of compiling.
for f in tools/release-build.sh tests/release/dns-clear-locked.sh; do
  bash -n "$ROOT/$f" 2>"$T/out" && ok "$f parses" || bad "$f does not parse: $(head -1 "$T/out")"
done

# Review N6: -h printed a fixed line range and cut the header mid-paragraph.
# It must print the whole leading comment block: its last line is the one
# just before the first line of code.
helptest() {  # script path, label
  local want got
  want=$(awk 'NR>=5 && /^#/{l=$0} NR>=5 && !/^#/{print l; exit}' "$1" | sed 's/^# \{0,1\}//')
  got=$(bash "$1" -h 2>&1 | tail -1 | sed 's/^# \{0,1\}//')
  [ -n "$want" ] && [ "$got" = "$want" ] && ok "$2 -h prints its whole header" ||
    bad "$2 -h stops at '$got', the header ends at '$want'"
}
helptest "$ROOT/tools/release-build.sh" release-build.sh

[ $fails -eq 0 ] && echo "release-out: all checks passed" || echo "release-out: $fails check(s) failed"
exit $((fails > 0))
