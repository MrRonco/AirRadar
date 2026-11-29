# Checking a download

How to check the two firmware images of a release before you install one:

- `airradar-ota.bin`, the signed update you upload to a running panel at
  `/update`;
- `airradar-merged.bin`, the first-install image the
  [web installer](https://mrronco.github.io/AirRadar/flasher/) writes over
  USB.

A panel on v7.3.0 or later checks the signature of every update itself and
refuses an image that fails. The steps here let you run the same check on
your own computer first, and tie the first-install image, which nothing on
the board checks, to the signed one.

Every command was run for v7.3.0 on 2026-11-28, and the output shown is what
it printed. It needs `curl`, `shasum` (or `sha256sum`), `openssl` and the
usual shell tools. The commands were run with the LibreSSL 3.3.6 that macOS
ships as `openssl`, and again with OpenSSL 4.0.3. Both verify the signature
and give the same fingerprint. Their output differs in one place, the failed
check in step 2, and both are shown there.

## Get the files

Into an empty folder: the two images and the checksum file from the release,
and the public key from the source at the same tag.

```bash
base=https://github.com/MrRonco/AirRadar/releases/download/v7.3.0
curl -sSLO $base/airradar-ota.bin
curl -sSLO $base/airradar-merged.bin
curl -sSLO $base/SHA256SUMS
curl -sSLO https://raw.githubusercontent.com/MrRonco/AirRadar/v7.3.0/firmware/AirRadar/src/svc/ota_pubkey.h
```

## 1. Checksums

```bash
shasum -a 256 -c SHA256SUMS
```

```
airradar-merged.bin: OK
airradar-ota.bin: OK
```

On Linux, `sha256sum -c SHA256SUMS` does the same. For v7.3.0 the two values
are:

```
2df8cd23d98355ec14bac54d75880698a8a09e4724237fe10e52d1f6be72cbf8  airradar-merged.bin
7a246c1014724b16410f98a409220dda5a61fb0672c11fabafb21fdd2b5b8758  airradar-ota.bin
```

The copies in a checkout, [`flasher/`](../flasher/), are the same files and
carry their own checksum files:

```bash
cd flasher && shasum -a 256 -c airradar-ota.bin.sha256 airradar-merged.bin.sha256
```

```
airradar-ota.bin: OK
airradar-merged.bin: OK
```

A checksum shows that the download is whole and is the file the release
names. It comes from the same place as the file, so it does not show who
made it. The signature does more.

## 2. The update's signature

The signed update is the application image, then a 384-byte RSA-PSS
signature over its SHA-256, then zeros up to 512 bytes. Take the public key
out of the header, split the file, and verify.

```bash
sed -n 's/^ *"\(.*\)\\n"$/\1/p' ota_pubkey.h > ota_pub.pem

size=$(wc -c < airradar-ota.bin)
head -c $((size - 512)) airradar-ota.bin > app.bin
tail -c 512 airradar-ota.bin | head -c 384 > sig.bin

openssl dgst -sha256 -verify ota_pub.pem \
  -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:-2 \
  -signature sig.bin app.bin
```

```
Verified OK
```

The 128 bytes after the signature must all be zero. This counts the ones
that are not (the last `tr` strips the padding some versions of `wc` print):

```bash
tail -c 128 airradar-ota.bin | od -An -v -tx1 | tr -d ' 0\n' | wc -c | tr -d ' '
```

```
0
```

To see the check fail, change one byte of a copy:

```bash
cp app.bin tampered.bin
printf '\001' | dd of=tampered.bin bs=1 seek=4096 conv=notrunc 2>/dev/null
openssl dgst -sha256 -verify ota_pub.pem \
  -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:-2 \
  -signature sig.bin tampered.bin; echo "exit status $?"
```

With LibreSSL 3.3.6:

```
Verification Failure
exit status 1
```

OpenSSL 4.0.3 prints three `error:` lines first, one of them naming
`ossl_rsa_verify_PKCS1_PSS_mgf1:bad signature`, then:

```
Verification failure
exit status 1
```

Either way the exit status is 1, where the genuine image gives 0.

## 3. The first-install image holds the signed application

The merged image is the bootloader at 0x0, the partition table at 0x8000,
the boot selector at 0xe000 and the application at 0x10000. It carries no
signature. Its application, from 0x10000 (byte 65,536) to the end, must be
the one whose signature you just verified:

```bash
tail -c +65537 airradar-merged.bin | cmp - app.bin && echo identical
shasum -a 256 app.bin
```

```
identical
79b7b6146b2b15842e5701d63a3e88f257a011b4e475a0120f060c86fbacd319  app.bin
```

That hash is the one [`docs/hil/v7.3.0.md`](hil/v7.3.0.md) records, shortened,
for the application that was tested on the panel.

## 4. The key's fingerprint

The signature is only as good as the key it was checked against. Its
fingerprint is the SHA-256 of the public key in DER form:

```bash
openssl pkey -pubin -in ota_pub.pem -outform DER | shasum -a 256
```

```
9be8ad57061396cfa954b5261d27f6a076716c01b474a8639a492d85b91007a9  -
```

Compare it with the fingerprint in [`SECURITY.md`](../SECURITY.md#the-firmware-signing-key).
It is worth most when you compare it with a copy you got some other way or
at another time: an older checkout, or the notes of an earlier release.
`SECURITY.md` says how a key change is announced.

## What this does not prove

- **The first install trusts GitHub and the Pages site.** The installer
  page, ESP Web Tools and the merged image all come from this project's
  GitHub account, and nothing on the board checks the image the installer
  writes. ESP Web Tools' manifest has no field for a hash.
- **The merged image is not signed.** Step 3 covers its application. The
  64 KB before it (bootloader, partition table, boot selector) is covered by
  the checksum only, and the checksum comes from the same place as the file.
- **The key, the checksums and the images share one source.** Someone in
  control of the account could replace all three together. That is why the
  fingerprint is best compared with a copy from elsewhere.
- **It does not tie the image to the source.** You cannot yet rebuild the
  image and compare it byte for byte: it carries its build time. Two builds
  of the same v7.3.0 source differed in 70 bytes, which were that time and
  the hash and checksum fields that depend on it.
- **A signed image is not a newer image.** The signature binds the key, not
  the version, so any signed image installs over a later one
  ([`docs/ROADMAP.md`](ROADMAP.md), release provenance and downgrades).
