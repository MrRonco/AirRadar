#!/usr/bin/env bash
# Tests for tools/ota-sign.sh and tools/ota-keygen.sh, with THROWAWAY keys made
# in a temp dir. Never touches ~/.config/airradar or the committed header.
# Cross-checks the output with the esp32 core's own tools/bin_signing.py when
# it and python's `cryptography` are available.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
fails=0
ok()   { echo "ok   $1"; }
bad()  { echo "FAIL $1"; fails=$((fails + 1)); }
expect_fail() {   # name, then the command
  local name="$1"; shift
  if "$@" >"$T/out" 2>&1; then bad "$name (succeeded)"; else ok "$name"; fi
  grep -q "PRIVATE KEY" "$T/out" && bad "$name printed private key material"
}

export AR_OTA_PUBKEY_HEADER="$T/pub.h"
AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-keygen.sh" >"$T/kg" 2>&1 || bad "keygen"
AR_OTA_KEY="$T/b.pem" "$ROOT/tools/ota-keygen.sh" --header >/dev/null 2>&1 &&
  bad "keygen --header without a key" || ok "keygen --header needs an existing key"
cp "$T/pub.h" "$T/pub.a.h"
AR_OTA_KEY="$T/b.pem" "$ROOT/tools/ota-keygen.sh" >/dev/null 2>&1   # key B, header now B
cp "$T/pub.a.h" "$T/pub.h"                                          # firmware trusts A
grep -q "PRIVATE KEY" "$T/kg" "$T/pub.h" && bad "keygen printed private key material"
before=$(openssl dgst -sha256 -r "$T/a.pem")
AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-keygen.sh" >/dev/null 2>&1
[ "$(openssl dgst -sha256 -r "$T/a.pem")" = "$before" ] && ok "keygen never overwrites a key" ||
  bad "keygen overwrote a key"

{ printf '\xe9'; head -c 20000 /dev/urandom; } > "$T/fw.bin"
if AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-sign.sh" "$T/fw.bin" "$T/fw.signed.bin" >"$T/out" 2>&1; then
  ok "signs with the trusted key"
else
  bad "signing with the trusted key: $(cat "$T/out")"
fi
grep -q "PRIVATE KEY" "$T/out" && bad "sign printed private key material"
[ "$(wc -c < "$T/fw.signed.bin" | tr -d ' ')" -eq 20513 ] && ok "output is image + 512" ||
  bad "output size"
cmp -s <(head -c 20001 "$T/fw.signed.bin") "$T/fw.bin" && ok "image bytes unchanged" ||
  bad "image bytes changed"
[ "$(tail -c 128 "$T/fw.signed.bin" | od -v -An -tx1 | tr -d ' \n' | tr -d 0)" = "" ] &&
  ok "signature padded with zeros to 512" || bad "padding not zero"

BS="$(ls "$HOME"/Library/Arduino15/packages/esp32/hardware/esp32/*/tools/bin_signing.py 2>/dev/null | tail -1)"
if [ -n "$BS" ] && python3 -c 'import cryptography' 2>/dev/null; then
  openssl pkey -in "$T/a.pem" -pubout -out "$T/a.pub" 2>/dev/null
  if python3 -I "$BS" --verify "$T/fw.signed.bin" --pubkey "$T/a.pub" 2>&1 | grep -q SUCCESSFUL; then
    ok "the core's bin_signing.py verifies the output"
  else
    bad "bin_signing.py rejects the output"
  fi
else
  echo "skip bin_signing.py cross-check (core tool or python cryptography missing)"
fi

expect_fail "refuses a key the firmware does not trust" \
  env AR_OTA_KEY="$T/b.pem" "$ROOT/tools/ota-sign.sh" "$T/fw.bin" "$T/x.bin"
chmod 644 "$T/a.pem"
expect_fail "refuses a group/world-readable key" \
  env AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-sign.sh" "$T/fw.bin" "$T/x.bin"
chmod 600 "$T/a.pem"
head -c 20000 /dev/urandom > "$T/junk.bin"; printf '\x00' | dd of="$T/junk.bin" bs=1 count=1 conv=notrunc 2>/dev/null
expect_fail "refuses a file that is not an ESP image" \
  env AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-sign.sh" "$T/junk.bin" "$T/x.bin"
printf '\xe9tiny' > "$T/tiny.bin"
expect_fail "refuses a too-small image" \
  env AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-sign.sh" "$T/tiny.bin" "$T/x.bin"
expect_fail "refuses a missing key" \
  env AR_OTA_KEY="$T/none.pem" "$ROOT/tools/ota-sign.sh" "$T/fw.bin" "$T/x.bin"
expect_fail "refuses in == out" \
  env AR_OTA_KEY="$T/a.pem" "$ROOT/tools/ota-sign.sh" "$T/fw.bin" "$T/fw.bin"

# R2-S8: keygen must chmod only a directory it created. AR_OTA_KEY in an
# existing shared directory used to tighten that directory to 0700.
mkdir -p "$T/shared"; chmod 755 "$T/shared"
AR_OTA_KEY="$T/shared/k.pem" "$ROOT/tools/ota-keygen.sh" >/dev/null 2>&1 || bad "keygen in a shared dir"
mode=$(python3 -c 'import os,sys; print(format(os.stat(sys.argv[1]).st_mode & 0o777, "o"))' "$T/shared")
[ "$mode" = "755" ] && ok "keygen leaves an existing directory's mode alone" ||
  bad "keygen changed an existing directory to $mode"
AR_OTA_KEY="$T/fresh/sub/k.pem" "$ROOT/tools/ota-keygen.sh" >/dev/null 2>&1 || bad "keygen in a new dir"
mode=$(python3 -c 'import os,sys; print(format(os.stat(sys.argv[1]).st_mode & 0o777, "o"))' "$T/fresh/sub")
[ "$mode" = "700" ] && ok "keygen makes a directory it creates 0700" ||
  bad "keygen made its new directory $mode"

[ $fails -eq 0 ] && echo "ota-sign: all checks passed" || echo "ota-sign: $fails check(s) failed"
exit $((fails > 0))
