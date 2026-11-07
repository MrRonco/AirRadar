#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Sign an OTA image for /update.
#
#   tools/ota-sign.sh <in.bin> <out.bin>
#
# Key: $AR_OTA_KEY (default ~/.config/airradar/ota-signing-key.pem).
#
# Output = in.bin || RSA-PSS(SHA-256, max salt) signature || zero padding to
# 512 bytes: the format of the esp32 core's tools/bin_signing.py, which is
# what svc/ota.cpp verifies with the core's UpdaterRSAVerifier. Before writing
# anything the script checks that the key's public half is the one compiled
# into the firmware (ota_pubkey.h), and afterwards it verifies its own output,
# so a wrong key or a bad signature never leaves this script. The private key
# is only ever passed to openssl by path; nothing here prints it.
set -euo pipefail
umask 077

die() { echo "ota-sign: $*" >&2; exit 1; }
[ $# -eq 2 ] || die "usage: $0 <in.bin> <out.bin>"
IN="$1"; OUT="$2"
KEY="${AR_OTA_KEY:-$HOME/.config/airradar/ota-signing-key.pem}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HDR="${AR_OTA_PUBKEY_HEADER:-$ROOT/firmware/AirRadar/src/svc/ota_pubkey.h}"
SIG_BLOCK=512
APP_SLOT=3145728

command -v openssl >/dev/null || die "openssl not found"
[ -f "$IN" ] || die "no such image: $IN"
[ -r "$KEY" ] || die "cannot read the signing key: $KEY"
[ -r "$HDR" ] || die "cannot read the firmware's public key: $HDR"
[ "$(cd "$(dirname "$IN")" && pwd)/$(basename "$IN")" != \
  "$(mkdir -p "$(dirname "$OUT")" && cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")" ] ||
  die "in and out must differ"
perm="$(stat -f %Lp "$KEY" 2>/dev/null || stat -c %a "$KEY")"
case "$perm" in 600|400) ;; *) die "$KEY is mode $perm; it must be 0600 or 0400" ;; esac

size=$(wc -c < "$IN" | tr -d ' ')
[ "$size" -gt 4096 ] || die "$IN is $size bytes - not a firmware image"
[ $((size + SIG_BLOCK)) -le $APP_SLOT ] || die "$IN plus the signature exceeds the 3 MB app slot"
magic=$(head -c 1 "$IN" | od -An -tx1 | tr -d ' \n')
[ "$magic" = "e9" ] || die "$IN does not start with the ESP image magic 0xE9"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# The key must be the one the firmware trusts: compare public halves.
openssl pkey -in "$KEY" -pubout -out "$work/key.pub" 2>/dev/null || die "not a private key: $KEY"
sed -n 's/^ *"\(.*\)\\n"$/\1/p' "$HDR" > "$work/fw.pub"
cmp -s <(openssl pkey -pubin -in "$work/key.pub" -outform DER 2>/dev/null) \
       <(openssl pkey -pubin -in "$work/fw.pub" -outform DER 2>/dev/null) ||
  die "this key is not the one in $(basename "$HDR"); devices would reject the image"
bits=$(openssl pkey -pubin -in "$work/key.pub" -text -noout 2>/dev/null |
       sed -n 's/.*(\([0-9]*\) bit).*/\1/p' | head -1)
[ -n "$bits" ] && [ "$bits" -le 4096 ] || die "unsupported key size: ${bits:-unknown}"
salt=$(( bits / 8 - 32 - 2 ))   # PSS max salt: what the core's verifier expects

openssl dgst -sha256 -sign "$KEY" -sigopt rsa_padding_mode:pss \
  -sigopt rsa_pss_saltlen:$salt -out "$work/sig" "$IN" 2>/dev/null || die "signing failed"
siglen=$(wc -c < "$work/sig" | tr -d ' ')
[ "$siglen" -eq $((bits / 8)) ] || die "unexpected signature length $siglen"
openssl dgst -sha256 -verify "$work/key.pub" -sigopt rsa_padding_mode:pss \
  -sigopt rsa_pss_saltlen:$salt -signature "$work/sig" "$IN" >/dev/null 2>&1 ||
  die "self-check failed: the signature does not verify"

cat "$IN" "$work/sig" > "$work/out"
head -c $((SIG_BLOCK - siglen)) /dev/zero >> "$work/out"
chmod 644 "$work/out"
mv "$work/out" "$OUT"
sha=$(openssl dgst -sha256 -r "$OUT" | cut -d' ' -f1)
echo "ota-sign: $(basename "$OUT") = $size-byte image + $SIG_BLOCK-byte RSA-$bits signature block"
echo "ota-sign: sha256 $sha"
