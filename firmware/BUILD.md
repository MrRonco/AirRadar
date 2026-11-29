# Building & flashing AirRadar v7 (macOS)

Two paths: **A. arduino-cli** (recommended — copy-paste, reproducible) or
**B. Arduino IDE 2.x**. Both produce identical firmware. Section **C** covers
making the merged image for the one-click web flasher, **D** covers updates
over the air, **E** first-flash checklist.

---

## 0. One-time software install

```bash
# 1) USB driver for the board's CH343 UART (needs Rosetta on Apple Silicon):
brew install --cask wch-ch34x-usb-serial-driver

# 2) The build tool:
brew install arduino-cli
```

Plug the board in with a **USB-C data cable**. The port appears as
`/dev/cu.wchusbserial*` (or `/dev/cu.usbmodem*` for the native USB port).
If upload later says "No serial data received": flip the onboard **UART slide
switch** — it gates which port is wired to the flasher.

## 1. Install the ESP32 core + libraries (exact pins — do not drift)

```bash
arduino-cli config init --overwrite
arduino-cli config add board_manager.additional_urls \
  https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.10

arduino-cli lib install "lvgl@8.3.11" "LovyanGFX@1.2.25" \
  "ArduinoJson@6.21.6" "PubSubClient@2.8.0"
```

## 2. Place lv_conf.h  ← the step everyone gets wrong

LVGL looks for `lv_conf.h` **next to** (not inside) its library folder:

```bash
cp firmware/lv_conf.h ~/Documents/Arduino/libraries/lv_conf.h
```

If you ever see `lv_conf.h: No such file or directory` or hundreds of LVGL
config errors, this step is what's missing.

## 3. Compile & flash (path A — arduino-cli)

From the repo root:

```bash
FQBN='esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi,UploadSpeed=921600'
OUT=firmware/AirRadar/build/esp32.esp32.esp32s3

# One command on purpose: nothing is uploaded unless the build was clean AND
# the linked image passes the rule 42 check (below).
arduino-cli compile --clean --fqbn "$FQBN" --export-binaries firmware/AirRadar &&
  tests/release/dns-clear-locked.sh "$OUT/AirRadar.ino.elf" &&
  arduino-cli upload --fqbn "$FQBN" -p /dev/cu.wchusbserial* --input-dir "$OUT" firmware/AirRadar
arduino-cli monitor -p /dev/cu.wchusbserial* -c baudrate=115200
```

`PSRAM=opi` is the setting that black-screens the device if missed.

`firmware/AirRadar/build_opt.h` must stay beside the `.ino`. The core's
`platform.txt` copies it into the build and passes it to every compile: the
sketch, the core's own libraries (built from source with each sketch) and the
core itself. It carries three flags:

- `-DUPDATE_SIGN` turns on the core's signed-update support. `src/svc/ota.cpp`
  refuses to compile without it, rather than producing firmware that accepts
  unsigned updates.
- `-Ddns_clear_cache=ar_dns_clear_cache_locked` sends the core's one bare call to
  lwIP's `dns_clear_cache()` (in `NetworkManager::hostByName()`) to
  `src/net/dns_lock.cpp`, which makes it under the TCPIP core lock (`CLAUDE.md`
  rule 42). Without it a Wi-Fi rejoin can reboot the panel on an lwIP assert.
- `-Dlwip_getaddrinfo=ar_lwip_getaddrinfo_counted` counts the lookups in flight,
  so `/metrics` can say whether a cache clear met one (HIL item 28).

**A change to `build_opt.h` is not seen by a build folder that already exists.**
The file reaches the compiler as a response file (`@build_opt.h`), which is
never a dependency: measured with arduino-cli 1.5.1, changing only
`build_opt.h` and rebuilding recompiled **nothing**, not one of the 335 library
objects and not even `dns_lock.cpp`, so its compile-time check never ran. A
reused folder therefore links whatever was compiled before. With the rule 42
redirect missing from the Network library object, that is RC5's crash, in an
image every compile-time check passed. That is why:

- the command above is `--clean`. Do not drop it;
- `tests/release/dns-clear-locked.sh` is the only check of what was linked: it
  reads the ELF and fails unless `hostByName()` goes through the locked
  wrapper, the glue is straight-line code that takes and releases the lock,
  and nothing else in the image reaches the bare clear (`CLAUDE.md` rule 42
  says what it cannot see). Run it on every image you flash.
  `tools/release-build.sh` runs it and builds `--clean` too;
- `src/net/dns_lock.cpp`'s `#error` and `static_assert` only catch a missing
  flag in a **clean** build.

This is how the fix reaches every build with no linker flag: the core's link
step takes no flags from the sketch, so a linker `--wrap` could only be passed
by `arduino-cli --build-property`, never by the IDE. Do not move the flags out
of `build_opt.h`. The file is a compiler response file, so it cannot hold
comments.

The bench-only `/api/heapwalk` endpoint (heap blocks *with their contents*) is
compiled in only when `AR_DIAG` is defined: uncomment it in `src/config.h`, or
add `-DAR_DIAG` to a local `build_opt.h`. Never enable it in an image you give
to anyone.

## 3-alt. Arduino IDE 2.x (path B)

1. Boards Manager → install **esp32 by Espressif** `3.3.10`.
2. Library Manager → install the four pinned libraries from step 1.
3. Do step 2 (lv_conf.h) — the IDE uses the same `~/Documents/Arduino/libraries`.
4. Open `firmware/AirRadar/AirRadar.ino`.
5. Tools:
   | Setting | Value |
   |---|---|
   | Board | ESP32S3 Dev Module |
   | USB CDC On Boot | Enabled |
   | Flash Mode | QIO 80 MHz |
   | Flash Size | 16 MB (128 Mb) |
   | Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) |
   | PSRAM | **OPI PSRAM** |
   | Upload Speed | 921600 |
6. **First, if this sketch was ever built in the IDE before you pulled a change
   to `build_opt.h`** (including the one that added rule 42's flags): quit the
   IDE and delete its build folders. The IDE has no clean build; it keeps one
   folder per sketch under the OS cache (macOS `~/Library/Caches/arduino/sketches/`,
   Linux `~/.cache/arduino/sketches/`), and it does not rebuild on a
   `build_opt.h` change (section 3). Deleting the whole `sketches` folder is safe.
7. Sketch › **Export Compiled Binary**, then check the image before uploading:
   `tests/release/dns-clear-locked.sh firmware/AirRadar/build/esp32.esp32.esp32s3/AirRadar.ino.elf`.
   The IDE cannot run this check itself; it is the only proof that the rule 42
   redirect was linked.
8. Upload.

The IDE reads `build_opt.h` from the sketch folder exactly as `arduino-cli` does,
so nothing extra is needed for the flags themselves. Keep the file in the folder
when copying the sketch elsewhere. On the device, `airradar_dns_cache_clears_total`
on `/metrics` must be above 0 once the panel has fetched anything by hostname
(the map, weather, or a hostname feeder): every boot clears once, at its first
hostname lookup. A panel that has and still reads 0 is running a build whose
Network library missed the redirect. With weather on, the firmware says so
itself: `airradar_dns_redirect_missing 1` and one `[dns] WARNING` line on
serial.

## C. Merged image for the web flasher (ESP Web Tools)

### C.0 Release builds: `tools/release-build.sh`

Every image that is published (`flasher/*.bin`, release assets) comes from this
script. It does the rest of this section in one step and refuses to finish if any
check fails:

```bash
tools/release-build.sh                 # -> build/release/ (gitignored)
tools/release-build.sh --out DIR --build-path DIR
AR_CTAGS=/path/to/native/ctags tools/release-build.sh   # Apple silicon without Rosetta
```

`--out` must not exist yet, be empty, or be an earlier output of the script (it
holds a `.airradar-release` marker). Anything else is refused before the
preflight, and only the release files themselves are ever replaced.
`--build-path` follows the same rule with its own marker, `.airradar-build`,
because the compile is `--clean` and arduino-cli empties the build path it is
given. The script builds in its `arduino/` subfolder, which is all `--clean`
ever empties, and refuses a build path that is `--out`, holds it or sits
inside it. Because anyone can write a marker, `arduino/` itself must be a real
directory, not a symlink, holding nothing or an earlier arduino-cli build (with
its `build.options.json`); that holds for the default, `build/release-obj/`,
too, which is otherwise the script's own.

1. **Preflight**, before any compile: `arduino-cli`, core **3.3.10**, `esptool`,
   `boot_app0.bin`, `tools/ota-sign.sh` present and executable, and the signing key
   named by **`$AR_OTA_KEY`** (default `~/.config/airradar/ota-signing-key.pem`)
   present with mode 0600. A missing signer or key stops it with a message saying so.
2. **Host tests**: `make -B -C tests/host test`, run with the caller's `MAKEFLAGS`,
   `MFLAGS`, `MAKEOVERRIDES`, `GNUMAKEFLAGS`, `MAKELEVEL` and `MAKEFILES` removed
   (`MAKEFLAGS=i` once turned a failing suite into exit 0, and `MAKEFLAGS=n` ran
   nothing). The exit status is not enough: both suites must print
   `N tests, 0 failed checks` with N above 0, and nothing may report a failure.
   The core-lock check (step 4) reads the image, not `coreLockRun()`'s decisions;
   the host suite is what tests those (`CLAUDE.md` rule 42).
3. **Compile** `--clean`, with `-ffile-prefix-map=$HOME=~` on the C, C++ and assembler flags
   (`compiler.{c,cpp,S}.extra_flags`). Without it every `__FILE__` and `assert()`
   string carries the builder's home directory — the username was in every binary
   released up to v7.2.6. The app, bootloader and partition table are then searched
   with `strings`, and any `$HOME`, `/Users/<name>`, `/home/<name>` or `/private/tmp/`
   path fails the build.
4. **Core-lock check** (`CLAUDE.md` rule 42): `tests/release/dns-clear-locked.sh`
   disassembles the linked ELF and fails unless the core's `hostByName()` calls
   `ar_dns_clear_cache_locked()`, nothing else reaches lwIP's `dns_clear_cache()`,
   and the wrapper's glue is straight-line code that takes and releases the TCPIP
   core lock. The compile is `--clean` (step 3), so a failure here is a source
   problem, never a stale object, unless every FAIL line says `not inside`,
   `not classified` or `inside a reachable instruction, but`: then it is a
   call or jump byte pattern the check could not show to be a coincidence.
   Decode it from the nearest stream start the FAIL line names
   (`objdump -d --start-address=`), or from a branch target or stored address
   before it, never from objdump's whole-image listing, which loses sync after
   alignment pads and shows a real call there as the middle of another
   instruction. A stored word at the hit means something can enter there.
   Until that is settled the image does not ship. `tests/release/test_dns_clear_locked.sh` is the
   check's own test: it rebuilds the sketch with every known mutant of the glue
   and requires each to fail. Run it by hand after changing the glue or the check.
5. **Sign** the app: `tools/ota-sign.sh <app.bin> build/release/airradar-ota.bin`. The
   script checks the result is the app with the signature *appended*, so the app in the
   merged image and the app in the OTA image are the same bytes.
6. **Merge** with `--flash-mode keep` (below), then the **component check**: each part
   byte-identical to the build output, byte 2 = `0x02` (DIO), and NVS
   (`0x9000-0xdfff`) all `0xFF`.
7. **Hashes**: `airradar-merged.bin.sha256`, `airradar-ota.bin.sha256` and `SHA256SUMS`.

It never writes to `flasher/`. Copying the two images and their `.sha256` files there,
with `manifest.json` and `index.html` at the new version, is the release commit.

The rest of this section is what the script does, step by step, for when it needs
debugging.

`--export-binaries` drops artifacts into
`firmware/AirRadar/build/esp32.esp32.esp32s3/`. Merge them into the single
image the flasher page expects:

```bash
BUILD=firmware/AirRadar/build/esp32.esp32.esp32s3
BOOTAPP=$(find ~/Library/Arduino15/packages/esp32 -name boot_app0.bin | head -1)

python3 -m esptool --chip esp32s3 merge_bin -o flasher/airradar-merged.bin \
  --flash_mode keep --flash_freq keep --flash_size 16MB \
  0x0     "$BUILD/AirRadar.ino.bootloader.bin" \
  0x8000  "$BUILD/AirRadar.ino.partitions.bin" \
  0xe000  "$BOOTAPP" \
  0x10000 "$BUILD/AirRadar.ino.bin"
```

**`keep`, not `qio` — this one bricks the installer.** `--flash-mode` PATCHES
byte 2 of the bootloader header at offset 0, and the ROM reads that byte to
configure the flash interface *before* it loads anything. The Arduino core
builds the bootloader as **DIO (0x02)** on this board; forcing `qio` rewrites
it to 0x00 and the ROM then cannot read flash, so it hangs and the RTC/TG0
watchdogs reset it forever:

```
rst:0x10 (RTCWDT_RTC_RST) / rst:0x7 (TG0WDT_SYS_RST)
load:0x3fce2820,len:0x10cc
ets_loader.c 78
```

Nothing else is wrong with such an image — every offset, magic, digest and the
app itself verify fine, which is why it survived review. The app's OWN header
still says QIO and the bootloader reconfigures the interface once it is
running; only the bootloader's header has to match how the ROM must read
flash. `keep` leaves all three parameters exactly as the core built them.

Verify by comparison, not by flashing a working device — the merged image is a
FIRST-INSTALL image and installing it erases NVS (`merge_bin` pads the gaps
with 0xFF, and 0x9000-0xdfff is the NVS partition). The check that settles it
costs nothing:

```bash
# every component byte-identical to what arduino-cli flashes and boots
python3 - <<'EOF'
B='firmware/AirRadar/build/esp32.esp32.esp32s3/'
m=open('flasher/airradar-merged.bin','rb').read()
import glob
import os
BA=glob.glob(os.path.expanduser('~/Library/Arduino15/packages/esp32/**/boot_app0.bin'), recursive=True)[0]
for name, off, path in (('bootloader',0x0,B+'AirRadar.ino.bootloader.bin'),
                        ('partitions',0x8000,B+'AirRadar.ino.partitions.bin'),
                        ('boot_app0',0xe000,BA),
                        ('app',0x10000,B+'AirRadar.ino.bin')):
    b=open(path,'rb').read()
    print(name, 'OK' if m[off:off+len(b)]==b else 'DIFFERS')
print('flash-mode byte', hex(m[2]), '- must be 0x2 (DIO) on this board')
EOF
```

All four must print `OK`. With `keep` there is nothing for esptool to patch, so
**byte-identity is the expected result, not a lucky one** — a `DIFFERS` on any
line means a flag rewrote something, which is precisely the failure this section
exists to catch. Check `m[2]` explicitly anyway: it is the one byte whose wrong
value produces an image that passes every other test and still cannot boot.

(`esptool` ships inside the esp32 core at
`~/Library/Arduino15/packages/esp32/tools/esptool_py/*/esptool`; note that 5.x
spells the subcommand `merge-bin` and the flags `--flash-mode/--flash-freq/
--flash-size`.) The OTA image is the app with its signature appended, which is
`tools/ota-sign.sh "$BUILD/AirRadar.ino.bin" flasher/airradar-ota.bin` (v7.3.0 and
later accept nothing unsigned on `/update`).

Then bump `flasher/manifest.json` and the footer in `flasher/index.html` to match
`AR_VERSION`, commit both bins, and enable GitHub Pages from the repository
**root** — Pages cannot publish an arbitrary `flasher/` folder, so the installer
lives at `/flasher/` underneath the site root. Pages does not serve the whole
repo: the root `_config.yml` excludes everything but the installer, the licence
texts (`LICENSE`, `LICENSES/`) and a small root page, and `tools/policy-check.sh`
(`pages-scope`) fails when a new top-level path is neither excluded nor allowed.

## D. Updates after the first flash — no cable needed

Open `http://airradar.local/` → **Firmware** section → choose
**`airradar-ota.bin`** from the release (the signed app image, not the merged
image) → Upload & flash. Since v7.3.0 the device installs **only images signed
with the release key**: the `AirRadar.ino.bin` that a plain compile produces is
unsigned and is refused with a 500 and no reboot. To install your own build, flash
it over USB (section 3), or sign it with your own key (`tools/ota-keygen.sh`
writes the key and `src/svc/ota_pubkey.h`; `tools/ota-sign.sh <in.bin> <out.bin>`
signs with `$AR_OTA_KEY`). A device running a build with your key accepts only
your key.

A new image is on probation until it has run: display up, one loop pass, and
Wi-Fi up for 15 s (or 120 s without Wi-Fi). A reset before that boots the
previous image again. USB-flashed images are not on probation.

Set a **Web & API password** first, **on the panel** (Settings → Network → Web
password, 8–64 characters). With none set, `/update` and every other route that changes what the
device runs or where it connects answers 403, and no web route can set the first
password. It does not lock the panel itself, which is why it is no longer called
a panel password.

**Release key:** losing `$AR_OTA_KEY` means every v7.3.0+ device can only be
updated over USB. Keep an offline backup.

OTA keeps NVS, so settings survive. The merged image does not — see section C.

## E. First-flash checklist (bring-up truths)

1. **Black screen?** Tools → PSRAM must be **OPI PSRAM**. It's the #1 cause.
2. **Psychedelic / wrong colors?** The installed `lv_conf.h` must be this repo's
   `firmware/lv_conf.h` (section 2), which has `LV_COLOR_16_SWAP 0`: LVGL works
   in plain RGB565, and `flush_cb` in `src/hal/hal_display.cpp` does the byte
   swap the panel needs. Do not change `LV_COLOR_16_SWAP` or turn on
   `lcd.setSwapBytes()`: either one swaps twice, and `setSwapBytes(true)` also
   disables LovyanGFX's bulk-copy path (`CLAUDE.md` rule 10). Recompile with
   `--clean` after fixing the file.
3. **Touch dead?** A different board sample may latch GT911 at `0x14`:
   change `TOUCH_I2C_ADDR` in `src/hal/hal_display.cpp`.
4. **Upload fails?** Flip the UART slide switch; retry.
5. First boot with no stored Wi-Fi opens the guided setup: Wi-Fi, location, then the
   optional password and feeder URL ([`docs/INSTALL.md`](../docs/INSTALL.md#first-boot),
   *First boot*). The main screen stays
   out of reach until a Wi-Fi network is stored and a location is saved.
6. Weather and routes appear within ~30 s of Wi-Fi connecting. The scope shows
   the dark floor until the first map stitch lands (Esri World Dark Gray Base,
   keyless; `/metrics`: `airradar_map_status{reason="ok"}`). If it never does,
   that reading says why. See the README's Data sources.
7. **Caches never mount?** The cache partition is formatted only when it is
   fully erased. A partition that is corrupted (for example by a power cut during
   its very first format) stays unmounted, with the map cache off
   and everything else working, until you erase that partition. Erase only the
   cache region, which keeps NVS and so your settings:
   `esptool --chip esp32s3 erase-region 0x610000 0x9E0000` (the `ffat` entry of
   `app3M_fat9M_16MB`). The next boot formats it as a first boot.
