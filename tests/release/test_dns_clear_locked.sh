#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# The rule 42 ELF check, tested against real builds (round-3 review N2): a
# checker that has never been seen to fail proves nothing (rules 18 and 27).
#
#   tests/release/test_dns_clear_locked.sh [WORKDIR]
#
# Copies the sketch to WORKDIR (default: a new temporary directory, removed
# afterwards), then:
#   1. builds it unchanged: the check must say ok;
#   2. builds every mutant in tests/release/dns_clear_mutants.py, each one
#      edit to the glue that a real build compiles: the check must FAIL;
#   3. reproduces a stale Network library object the way it happens: a clean
#      build without build_opt.h's redirects, then the real files restored
#      and an ordinary rebuild in the same build path. The check must FAIL and
#      say STALE. If arduino-cli ever starts rebuilding the library on a
#      build_opt.h change there is nothing stale to test, and it says so.
# Needs arduino-cli with core 3.3.10 and the sketch's libraries: the same
# setup as tools/release-build.sh. It takes about ten minutes (two full
# builds, one incremental build per mutant and one for the stale case). Run it after any change to
# net/dns_lock.cpp, build_opt.h or the checker. Nothing leaves WORKDIR.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
HERE="$ROOT/tests/release"
FQBN='esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi,UploadSpeed=921600'
fails=0
ok()  { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
die() { echo "test_dns_clear_locked: $*" >&2; exit 2; }

command -v arduino-cli >/dev/null || die "arduino-cli not found in PATH"
command -v python3 >/dev/null || die "python3 not found in PATH"
if [ $# -ge 1 ]; then W=$1; mkdir -p "$W" || die "cannot create $W"
  [ -z "$(ls -A "$W")" ] || die "$W is not empty"
else W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; fi

props=$(arduino-cli compile --fqbn "$FQBN" --show-properties "$ROOT/firmware/AirRadar" 2>&1) ||
  die "arduino-cli could not report the build properties: $(printf '%s\n' "$props" | tail -1)"
XBIN=$(printf '%s\n' "$props" | sed -n 's/^compiler\.path=//p' | head -1); XBIN=${XBIN%/}
[ -x "$XBIN/xtensa-esp32s3-elf-nm" ] || die "xtensa toolchain not found (compiler.path '$XBIN')"

SK="$W/AirRadar"
fresh() {   # the sketch, unmutated, without any build folder of its own
  rm -rf "$SK" && mkdir -p "$SK" &&
    (cd "$ROOT/firmware/AirRadar" && tar --exclude ./build -cf - .) | (cd "$SK" && tar -xf -)
}
reset() {   # only the two files rule 42 lives in, so a rebuild stays incremental
  cp "$ROOT/firmware/AirRadar/src/net/dns_lock.cpp" "$SK/src/net/dns_lock.cpp" &&
    cp "$ROOT/firmware/AirRadar/build_opt.h" "$SK/build_opt.h"
}
build() {   # build path, log name
  arduino-cli compile --fqbn "$FQBN" --build-path "$1" "$SK" > "$W/$2.log" 2>&1
}
check() {   # build path -> output in $W/check.out, rc returned
  "$HERE/dns-clear-locked.sh" "$1/AirRadar.ino.elf" "$XBIN" > "$W/check.out" 2>&1
}

# 1. the real build
fresh || die "cannot copy the sketch"
build "$W/obj" pristine || die "the unmodified sketch does not build (see $W/pristine.log)"
if check "$W/obj"; then ok "unmodified build: $(head -1 "$W/check.out" | cut -c1-60)..."
else bad "unmodified build fails the check:"; sed 's/^/     /' "$W/check.out"; fi

# 2. every mutant: one incremental build each in the same build path
while IFS= read -r m; do
  reset || die "cannot restore the sketch"
  python3 -I "$HERE/dns_clear_mutants.py" apply "$m" "$SK" || die "mutant '$m' could not be applied"
  touch "$SK/src/net/dns_lock.cpp"
  if ! build "$W/obj" mutant; then bad "mutant $m does not build (fix the mutant): $(grep -m1 'error' "$W/mutant.log")"; continue; fi
  if check "$W/obj"; then bad "mutant $m PASSES the check"
  else ok "mutant $m: $(grep -m1 '^FAIL' "$W/check.out" | cut -c6-110)"; fi
done < <(python3 -I "$HERE/dns_clear_mutants.py" list)

# 3. a stale Network library object, made the way it happens in practice
reset || die "cannot restore the sketch"
printf -- '-DUPDATE_SIGN\n' > "$SK/build_opt.h"
python3 -I - "$SK/src/net/dns_lock.cpp" <<'PY' || die "cannot strip the compile-time guards"
import re, sys
p = sys.argv[1]; s = open(p).read()
s = re.sub(r'#ifndef dns_clear_cache\n#error[^\n]*\n#endif\n#ifndef lwip_getaddrinfo\n#error[^\n]*\n#endif\n', '', s)
s = re.sub(r'static_assert\(arDnsStrEq[^;]*;\n', '', s)
open(p, "w").write(s)
PY
grep -q '^#error "build_opt.h' "$SK/src/net/dns_lock.cpp" && die "the guards were not stripped (dns_lock.cpp changed shape)"
arduino-cli compile --clean --fqbn "$FQBN" --build-path "$W/obj-stale" "$SK" > "$W/stale1.log" 2>&1 ||
  die "the redirect-less build failed (see $W/stale1.log)"
reset || die "cannot restore the sketch"
build "$W/obj-stale" stale2 || die "the rebuild with build_opt.h restored failed (see $W/stale2.log)"
nmo=$(find "$W/obj-stale/libraries/Network" -name NetworkManager.cpp.o | head -1)
if [ -n "$nmo" ] && "$XBIN/xtensa-esp32s3-elf-nm" "$nmo" | grep -q ' U dns_clear_cache$'; then
  if check "$W/obj-stale"; then bad "stale Network object PASSES the check"
  elif grep -q 'STALE' "$W/check.out"; then ok "stale Network object: fails, and the hint says STALE"
  else bad "stale Network object fails, but the hint does not say STALE"; fi
else
  echo "note arduino-cli rebuilt NetworkManager.cpp.o after the build_opt.h change: no stale object to test"
fi

[ $fails -eq 0 ] && echo "dns-clear-locked mutants: all passed" || echo "dns-clear-locked mutants: $fails failed"
[ $fails -eq 0 ]
