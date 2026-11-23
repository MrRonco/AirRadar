#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# release-build.sh -- build the two release images, signed and checked.
#
#   tools/release-build.sh [--out DIR] [--build-path DIR]
#
# Produces, in --out (default build/release/, which is gitignored):
#   airradar-ota.bin         the app, signed by tools/ota-sign.sh, for /update
#   airradar-merged.bin      bootloader + partitions + boot_app0 + app, for the
#                            web flasher (a FIRST-INSTALL image: it wipes NVS)
#   *.bin.sha256, SHA256SUMS sha256sum-format hashes
#
# --out must not exist yet, be empty, or be a previous output of this script
# (it holds .airradar-release). Only the files named above are replaced; the
# directory itself is never deleted (review R2-S8: `--out .` used to run
# rm -rf on the working directory).
#
# --build-path (default build/release-obj/) follows the same rule with its own
# marker, .airradar-build, because the compile is --clean and arduino-cli
# empties the build path it is given. The script hands arduino-cli the
# subfolder arduino/ inside it, which is all that --clean ever empties. It
# must not be --out, contain it or sit inside it.
#
# It never touches flasher/. Copying these into flasher/ is the release commit,
# made by a person, after the RC soak (CLAUDE.md "Testing and review" 6-7).
#
# Why each step exists:
#   - prefix maps: __FILE__ and assert() strings otherwise carry the builder's
#     home directory into every binary (leak hunt L7). Every path under $HOME
#     is rewritten to "~", and the images are then searched to prove it.
#   - signing: v7.3.0+ accepts only signed images on /update. The key is never
#     read here, only named to tools/ota-sign.sh through $AR_OTA_KEY.
#   - --flash-mode keep: rule 28. qio patches the DIO bootloader header and the
#     ROM boot-loops forever.
#   - component check: the merged image is verified by byte comparison against
#     the build output, never by installing it on a configured device.
#   - --clean: a release is built from scratch. arduino-cli does not rebuild
#     an object when build_opt.h changes (it is a response file, never a
#     dependency), so a reused build path can link objects compiled with other
#     flags -- rule 42's redirect among them.
#   - host tests: the core-lock check reads the image, not coreLockRun's
#     decisions; tests/host is what tests those, and a release runs it.
#   - core-lock check: rule 42. The core's hostByName() must reach lwIP's
#     dns_clear_cache() only through the locked wrapper, and the wrapper's
#     glue must really take the lock; read off the linked ELF, because a
#     stale library object passes every compile-time check.
#
# Environment:
#   AR_OTA_KEY   signing key for tools/ota-sign.sh
#                (default ~/.config/airradar/ota-signing-key.pem)
#   AR_CTAGS     optional ctags binary, for Macs without Rosetta (the bundled
#                ctags is x86-only)
#   ARDUINO15    optional, default ~/Library/Arduino15 (macOS) or ~/.arduino15
set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
SKETCH="$REPO/firmware/AirRadar"
SIGNER="$REPO/tools/ota-sign.sh"
FQBN='esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi,UploadSpeed=921600'
CORE_VERSION='3.3.10'
OUT="$REPO/build/release"
BUILD_PATH="$REPO/build/release-obj"
export AR_OTA_KEY="${AR_OTA_KEY:-$HOME/.config/airradar/ota-signing-key.pem}"

die() { echo "release-build: $*" >&2; exit 1; }
step() { echo "== $*"; }

while [ $# -gt 0 ]; do
  case "$1" in
    --out) OUT=${2:?--out needs a directory}; shift 2 ;;
    --build-path) BUILD_PATH=${2:?--build-path needs a directory}; shift 2 ;;
    -h|--help) awk 'NR>=5 && !/^#/{exit} NR>=5' "$0"; exit 0 ;;   # the whole header, however long
    *) die "unknown argument: $1 (try --help)" ;;
  esac
done

# ---- --out: never anything but our own output (review R2-S8) ----------------
MARKER=.airradar-release
OUT_FILES=(airradar-ota.bin airradar-merged.bin airradar-ota.bin.sha256
           airradar-merged.bin.sha256 SHA256SUMS)
if [ -e "$OUT" ] || [ -L "$OUT" ]; then
  { [ -d "$OUT" ] && [ ! -L "$OUT" ]; } ||
    die "--out $OUT exists and is not a directory: refusing to touch it"
  { [ -r "$OUT" ] && [ -x "$OUT" ]; } || die "--out $OUT is not readable: refusing to touch it"
  if [ ! -f "$OUT/$MARKER" ] && [ -n "$(ls -A "$OUT")" ]; then
    die "--out $OUT is not empty and is not a previous release output (no $MARKER): refusing to touch it"
  fi
fi

# ---- --build-path: the same rule, because --clean empties it (review N1) ----
# arduino-cli compile --clean deletes everything in the build path it is given.
# The script therefore owns --build-path (marker at its top) and hands
# arduino-cli a subfolder, ARD_BUILD, which is the only thing --clean touches.
# The default path is the script's own, under the checkout's gitignored build/.
BMARKER=.airradar-build
DEFAULT_BUILD_PATH="$REPO/build/release-obj"
canon() { python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$1"; }
if [ "$BUILD_PATH" != "$DEFAULT_BUILD_PATH" ] && { [ -e "$BUILD_PATH" ] || [ -L "$BUILD_PATH" ]; }; then
  { [ -d "$BUILD_PATH" ] && [ ! -L "$BUILD_PATH" ]; } ||
    die "--build-path $BUILD_PATH exists and is not a directory: refusing to touch it"
  { [ -r "$BUILD_PATH" ] && [ -x "$BUILD_PATH" ]; } ||
    die "--build-path $BUILD_PATH is not readable: refusing to touch it"
  if [ ! -f "$BUILD_PATH/$BMARKER" ] && [ -n "$(ls -A "$BUILD_PATH")" ]; then
    die "--build-path $BUILD_PATH is not empty and is not a previous build path of this script (no $BMARKER): refusing it, because the clean build would empty it"
  fi
fi
command -v python3 >/dev/null || die "python3 not found in PATH"
cb=$(canon "$BUILD_PATH"); co=$(canon "$OUT")
case "$cb/" in "$co"/*) die "--build-path $BUILD_PATH is --out or inside it: refusing it" ;; esac
case "$co/" in "$cb"/*) die "--out $OUT is inside --build-path $BUILD_PATH: refusing it" ;; esac
ARD_BUILD="$BUILD_PATH/arduino"
# The marker only vouches for the top folder, and anyone can write one. What
# --clean empties is arduino/, so it must be a real directory holding nothing
# but an earlier arduino-cli build (which always writes build.options.json),
# or nothing at all. This applies to the default path too (review R3-L1/R3-2).
if [ -L "$ARD_BUILD" ]; then
  die "--build-path $BUILD_PATH: its arduino/ is a symlink, which --clean would follow and empty: refusing it"
fi
if [ -e "$ARD_BUILD" ]; then
  [ -d "$ARD_BUILD" ] || die "--build-path $BUILD_PATH: its arduino/ is not a directory: refusing it"
  if [ -n "$(ls -A "$ARD_BUILD")" ] && [ ! -f "$ARD_BUILD/build.options.json" ]; then
    die "--build-path $BUILD_PATH: its arduino/ holds files arduino-cli did not write (no build.options.json): refusing it, because the clean build would empty it"
  fi
fi

# ---- preflight: everything that can fail without a compile fails first ------
step "preflight"
command -v arduino-cli >/dev/null || die "arduino-cli not found in PATH"
command -v python3 >/dev/null || die "python3 not found in PATH"
command -v strings >/dev/null || die "strings not found in PATH (binutils / Xcode CLT)"

[ -e "$SIGNER" ] || die "missing $SIGNER: the release cannot be signed.
  It is written by the OTA-signing work (WP-A) as: tools/ota-sign.sh <in.bin> <out.bin>"
[ -x "$SIGNER" ] || die "$SIGNER is not executable (chmod +x it)"
[ -f "$AR_OTA_KEY" ] || die "signing key not found at \$AR_OTA_KEY ($AR_OTA_KEY).
  Without it the image cannot be signed, and v7.3.0+ devices refuse unsigned
  OTA images. A lost key means those devices can only be updated over USB."
[ -r "$AR_OTA_KEY" ] || die "signing key at \$AR_OTA_KEY is not readable"
perm=$(python3 -c 'import os,sys; print(format(os.stat(sys.argv[1]).st_mode & 0o777, "o"))' "$AR_OTA_KEY")
case "$perm" in
  600|400) ;;
  *) die "signing key permissions are $perm; make it 0600 (chmod 600 \"\$AR_OTA_KEY\")" ;;
esac

installed=$(arduino-cli core list 2>/dev/null | awk '$1=="esp32:esp32"{print $2}')
[ "$installed" = "$CORE_VERSION" ] || die "esp32 core is '${installed:-absent}', release builds need $CORE_VERSION (CLAUDE.md)"

if [ -z "${ARDUINO15:-}" ]; then
  if [ -d "$HOME/Library/Arduino15" ]; then ARDUINO15="$HOME/Library/Arduino15"; else ARDUINO15="$HOME/.arduino15"; fi
fi
ESPTOOL=$(ls -d "$ARDUINO15"/packages/esp32/tools/esptool_py/*/esptool 2>/dev/null | sort -V | tail -1)
[ -n "$ESPTOOL" ] && [ -x "$ESPTOOL" ] || die "esptool not found under $ARDUINO15/packages/esp32/tools/esptool_py"
BOOTAPP="$ARDUINO15/packages/esp32/hardware/esp32/$CORE_VERSION/tools/partitions/boot_app0.bin"
[ -f "$BOOTAPP" ] || die "boot_app0.bin not found at $BOOTAPP"

VERSION=$(sed -n 's/^#define AR_VERSION *"\([^"]*\)".*/\1/p' "$SKETCH/src/config.h")
[ -n "$VERSION" ] || die "could not read AR_VERSION from config.h"
echo "   AirRadar $VERSION, core $CORE_VERSION, $(basename "$(dirname "$ESPTOOL")") esptool"

# ---- host tests: the logic layer, coreLockRun among it (review R3-L2) -------
# The core-lock check below reads the linked image: it proves the wrapper calls
# coreLockRun(ar_core_lock_ops, ...), not what coreLockRun decides. That
# function has real control flow, and the host suite is what tests it (rule 42,
# tests/host/test_core_lock.cpp). With no CI, the release runs the suite itself.
step "host tests"
command -v make >/dev/null || die "make not found in PATH: the host tests cannot run"
# make takes orders from the environment: MAKEFLAGS=i turns a failing suite
# into exit 0 and MAKEFLAGS=n runs nothing at all (review R4-M1). So the
# inherited make variables are removed, -B rebuilds rather than trusting an
# old binary, and the exit status alone is not believed: both suites must
# report a non-zero test count with 0 failed checks, and nothing may report
# a failure.
HOST_SUITES=2
hostrc=0
hostout=$(env -u MAKEFLAGS -u MFLAGS -u MAKEOVERRIDES -u GNUMAKEFLAGS -u MAKELEVEL -u MAKEFILES \
          make -B -C "$REPO/tests/host" test 2>&1) || hostrc=$?
hostpass=$(printf '%s\n' "$hostout" | grep -cE '^[1-9][0-9]* tests, 0 failed checks$' || true)
hostfail=$(printf '%s\n' "$hostout" | grep -cE '^[0-9]+ tests, [0-9]*[1-9][0-9]* failed checks$' || true)
if [ "$hostrc" -ne 0 ] || [ "$hostpass" -ne "$HOST_SUITES" ] || [ "$hostfail" -ne 0 ]; then
  printf '%s\n' "$hostout" | grep -E '^FAIL|failed checks|[Ee]rror' | tail -20 | sed 's/^/   /' || true
  die "the host tests did not pass (make exit $hostrc, $hostpass of $HOST_SUITES suites reported 0 failed checks, $hostfail reported failures), so the logic layer this build compiles (coreLockRun among it) is not the one that was tested: not releasing"
fi
printf '%s\n' "$hostout" | grep 'failed checks' | sed 's/^/   /' || true

# ---- build options: no bench-only image (heap trap review round 1) ----------
# build_opt.h is passed to every compile, so a -DAR_HEAPTRAP_SELFTEST or
# -DAR_DIAG left in it from a bench session would build the self-test (which
# drives internal RAM to the floor a minute after boot) or the heap walk
# (which prints raw heap bytes) into a signed release. The ELF gates below
# would catch both; this says why before a minute of compiling.
step "build options"
if bad_opts=$(grep -nE '(^|[[:space:]])-D[[:space:]]*AR_(HEAPTRAP_SELFTEST|DIAG)([=[:space:]]|$)' "$SKETCH/build_opt.h"); then
  printf '%s\n' "$bad_opts" | sed 's/^/   build_opt.h:/'
  die "build_opt.h defines a bench-only build option (above): remove it, a release never carries it"
fi
echo "   no bench-only options in build_opt.h"

# ---- compile ------------------------------------------------------------------
# -ffile-prefix-map covers __FILE__, assert strings and debug info alike
# (it implies -fmacro-prefix-map and -fdebug-prefix-map). Everything the build
# reads -- the core, the libraries, this checkout, the build path -- is under
# $HOME on a developer machine, so one map covers it. A $HOME containing spaces
# would split the flag, so refuse it rather than build a half-mapped binary.
case "$HOME" in *[[:space:]]*) die "\$HOME contains whitespace; the prefix map cannot be passed safely" ;; esac
MAP="-ffile-prefix-map=$HOME=~"

step "compile"
mkdir -p "$OUT" "$ARD_BUILD"
: > "$BUILD_PATH/$BMARKER"
for f in "${OUT_FILES[@]}"; do rm -f "$OUT/$f"; done   # ours only, never the directory
: > "$OUT/$MARKER"
args=(compile --clean --fqbn "$FQBN" --warnings default --build-path "$ARD_BUILD"
      --build-property "compiler.c.extra_flags=$MAP"
      --build-property "compiler.cpp.extra_flags=$MAP"
      --build-property "compiler.S.extra_flags=$MAP")
[ -n "${AR_CTAGS:-}" ] && args+=(--build-property "tools.ctags.path=$AR_CTAGS")
arduino-cli "${args[@]}" "$SKETCH"

APP="$ARD_BUILD/AirRadar.ino.bin"
BOOT="$ARD_BUILD/AirRadar.ino.bootloader.bin"
PART="$ARD_BUILD/AirRadar.ino.partitions.bin"
ELF="$ARD_BUILD/AirRadar.ino.elf"
for f in "$APP" "$BOOT" "$PART" "$ELF"; do [ -s "$f" ] || die "build output missing: $f"; done

# ---- rule 42: the core's DNS cache clear holds the TCPIP core lock -----------------
step "core-lock check (rule 42)"
# The disassembler from the toolchain this build used, not the newest installed.
# Captured first: under pipefail a failing arduino-cli inside a pipeline in an
# assignment would end the script with no message at all (review N4).
props=$(arduino-cli compile --fqbn "$FQBN" --show-properties "$SKETCH" 2>&1) ||
  die "arduino-cli could not report the build properties, so the core-lock check cannot run: $(printf '%s\n' "$props" | tail -1)"
XBIN=$(printf '%s\n' "$props" | sed -n 's/^compiler\.path=//p' | head -1)
XBIN=${XBIN%/}
[ -n "$XBIN" ] && [ -x "$XBIN/xtensa-esp32s3-elf-objdump" ] ||
  die "could not find the build's xtensa toolchain (arduino-cli compiler.path: '${XBIN:-unset}')"
if ! lockout=$("$REPO/tests/release/dns-clear-locked.sh" "$ELF" "$XBIN"); then
  echo "$lockout" | sed 's/^/   /'
  die "the core's DNS cache clear is not provably under the TCPIP core lock (rule 42).
  This build was --clean, so a stale object is not the cause: check that
  firmware/AirRadar/build_opt.h carries both rule 42 redirects and that
  src/net/dns_lock.cpp is intact. Never edit the check to pass. Not releasing"
fi
echo "$lockout" | sed 's/^/   /'

# ---- release ELF gates (heap trap review round 1, sec-M3 / code-M4) ---------------
# no-diag-endpoints, heaptrap-iram (rule 44), ota-rollback-hook (S7a) and
# net-task-flash (rule 45), all of them every time, through one script so none
# can be left out of a release.
step "release ELF gates"
if ! gateout=$("$REPO/tests/release/release-elf-gates.sh" "$ELF" "$XBIN" 2>&1); then
  printf '%s\n' "$gateout" | sed 's/^/   /'
  die "a release ELF gate failed (above). This build was --clean: fix the source, never the gate. Not releasing"
fi
printf '%s\n' "$gateout" | sed 's/^/   /'

# ---- prove no host path survived -------------------------------------------------
# The bootloader is prebuilt by Espressif and the app is ours; both are checked.
step "host-path check"
leaks=0
for f in "$APP" "$BOOT" "$PART"; do
  n=$(strings -a -n 5 "$f" | grep -cE "$HOME|(^|[^A-Za-z0-9_])/(Users|home)/[A-Za-z0-9._-]+|/private/tmp/" || true)
  if [ "$n" -gt 0 ]; then echo "   $(basename "$f"): $n string(s) with a host path"; leaks=$((leaks + n)); fi
done
[ "$leaks" -eq 0 ] || die "host paths remain in the images (above); not releasing"
echo "   no host paths in app, bootloader or partition table"

# ---- sign ------------------------------------------------------------------------
step "sign"
"$SIGNER" "$APP" "$OUT/airradar-ota.bin" || die "tools/ota-sign.sh failed"
python3 - "$APP" "$OUT/airradar-ota.bin" "$VERSION" <<'PY' || die "signed image check failed"
import sys
app, ota, ver = (open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read(), sys.argv[3])
# The core's signed-update format appends the signature to the image. The merged
# image carries the UNSIGNED app (the ROM does not check it), so the two must
# agree byte for byte on everything the bootloader actually loads.
if len(ota) <= len(app) or ota[:len(app)] != app:
    sys.exit("   signed image is not <app><signature>: the signer's format changed, "
             "and the merged image's app would no longer equal the OTA app")
if ver.encode() not in app:
    sys.exit(f"   app does not contain AR_VERSION {ver}")
print(f"   {len(ota) - len(app)} signature bytes appended to a {len(app)}-byte app")
PY

# ---- merge -----------------------------------------------------------------------
step "merge (--flash-mode keep, rule 28)"
"$ESPTOOL" --chip esp32s3 merge-bin -o "$OUT/airradar-merged.bin" \
  --flash-mode keep --flash-freq keep --flash-size 16MB \
  0x0     "$BOOT" \
  0x8000  "$PART" \
  0xe000  "$BOOTAPP" \
  0x10000 "$APP"

step "component check"
python3 - "$OUT/airradar-merged.bin" "$BOOT" "$PART" "$BOOTAPP" "$APP" <<'PY' || die "merged image check failed"
import sys
m = open(sys.argv[1], "rb").read()
bad = 0
for name, off, path in (("bootloader", 0x0, sys.argv[2]), ("partitions", 0x8000, sys.argv[3]),
                        ("boot_app0", 0xe000, sys.argv[4]), ("app", 0x10000, sys.argv[5])):
    b = open(path, "rb").read()
    ok = m[off:off + len(b)] == b
    bad += not ok
    print(f"   {name:<10} @0x{off:05x} {'OK' if ok else 'DIFFERS'}")
# Byte 2 of the bootloader header is what the ROM reads to set up flash access.
print(f"   flash-mode byte 0x{m[2]:02x}", "OK (DIO)" if m[2] == 0x02 else "WRONG: must be 0x02 (DIO)")
bad += m[2] != 0x02
# A first-install image must not carry anyone's settings.
nvs = m[0x9000:0xe000]
print("   NVS 0x9000-0xdfff", "all 0xFF" if nvs == b"\xff" * len(nvs) else "NOT EMPTY")
bad += nvs != b"\xff" * len(nvs)
sys.exit(1 if bad else 0)
PY

# ---- hashes ----------------------------------------------------------------------
step "hashes"
(
  cd "$OUT"
  for f in airradar-merged.bin airradar-ota.bin; do
    python3 -c 'import hashlib,sys; f=sys.argv[1]; print(hashlib.sha256(open(f,"rb").read()).hexdigest()+"  "+f)' "$f" > "$f.sha256"
  done
  cat airradar-merged.bin.sha256 airradar-ota.bin.sha256 > SHA256SUMS
  cat SHA256SUMS | sed 's/^/   /'
)

echo
echo "release images for $VERSION are in $OUT"
echo "flasher/ is unchanged; copying them there (with manifest.json and index.html"
echo "versions) is the release commit."
