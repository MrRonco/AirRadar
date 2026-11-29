# Third-party notices

AirRadar itself is licensed **GPL-3.0-or-later** (see [`LICENSE`](LICENSE)).

This file lists everything else that ships with it. It matters most for the
pre-built images in [`flasher/`](flasher/), because those **statically link** the
libraries below — distributing a binary carries the same notice obligations as
distributing the source.

Full licence texts are in [`LICENSES/`](LICENSES/).

---

## Compiled into the firmware binaries

| Component | Licence | Text |
|---|---|---|
| [LVGL](https://lvgl.io) 8.3.11 | MIT | [`MIT-LVGL.txt`](LICENSES/MIT-LVGL.txt) |
| [LovyanGFX](https://github.com/lovyan03/LovyanGFX) 1.2.25 | BSD-2-Clause (FreeBSD) | [`BSD-2-Clause-LovyanGFX.txt`](LICENSES/BSD-2-Clause-LovyanGFX.txt) |
| [TJpgDec](http://elm-chan.org/fsw/tjpgd/00index.html) R0.01c by ChaN, as modified for LovyanGFX 1.2.25, vendored and patched in `firmware/AirRadar/src/third_party/tjpgd/` (decodes the base-map tiles) | ChaN's TJpgDec licence (permissive; retain the notice) + BSD-2-Clause for the LovyanGFX changes | [`TJpgDec-ChaN.txt`](LICENSES/TJpgDec-ChaN.txt) |
| [ArduinoJson](https://arduinojson.org) 6.21.6 | MIT | [`MIT-ArduinoJson.txt`](LICENSES/MIT-ArduinoJson.txt) |
| [PubSubClient](https://github.com/knolleary/pubsubclient) 2.8 | MIT | [`MIT-PubSubClient.txt`](LICENSES/MIT-PubSubClient.txt) |
| [arduino-esp32](https://github.com/espressif/arduino-esp32) core 3.3.10 | LGPL-2.1-or-later | [`LGPL-2.1.txt`](LICENSES/LGPL-2.1.txt) |
| [ESP-IDF](https://github.com/espressif/esp-idf) v5.5.4: Espressif's own components, and its binary-only Wi-Fi, PHY and coexistence libraries | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 3.6.5, as carried by ESP-IDF | Apache-2.0 OR GPL-2.0-or-later; taken here under Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |

All of the above are compatible with GPL-3.0-or-later. Note that the Apache-2.0
components are compatible with GPL **version 3 only** — this project cannot be
distributed under GPL-2.0.

### Inside those libraries and the platform

The components above bring others with them. The tables below list the ones
found in the v7.3.0 images. They were read from the linker map of another
build of the same source tree, whose application differs from the published
one in 70 bytes (the build time, and the hash and checksum fields that depend
on it), and from the text strings in
[`flasher/airradar-ota.bin`](flasher/airradar-ota.bin). They list components,
not files: some carry further notices in individual source files (lwIP's PPP
sources, for one), and those are not reproduced here.

Bundled inside the libraries in the first table:

| Component | Where | Licence | Text |
|---|---|---|---|
| [pngle](https://github.com/kikuchan/pngle) (PNG decoder) | LovyanGFX 1.2.25 | MIT | [`MIT-pngle.txt`](LICENSES/MIT-pngle.txt) |
| miniz 1.15 by Rich Geldreich (the inflate routine only) | LovyanGFX 1.2.25 | Unlicense (public domain) | [`Unlicense-miniz.txt`](LICENSES/Unlicense-miniz.txt) |
| [printf](https://github.com/mpaland/printf) by Marco Paland | LVGL 8.3.11 | MIT | [`MIT-printf-Paland.txt`](LICENSES/MIT-printf-Paland.txt) |
| ESPmDNS library | arduino-esp32 3.3.10 | MIT | [`MIT-ESPmDNS.txt`](LICENSES/MIT-ESPmDNS.txt) |

Platform components, from ESP-IDF v5.5.4 and the compiler that built the
images (`xtensa-esp-elf` GCC 14.2.0, crosstool-NG `esp-14.2.0_20260121`):

| Component | Licence | Text |
|---|---|---|
| [lwIP](https://savannah.nongnu.org/projects/lwip/) (Espressif's fork), the TCP/IP stack | BSD-3-Clause | [`BSD-3-Clause-lwIP.txt`](LICENSES/BSD-3-Clause-lwIP.txt) |
| [FreeRTOS](https://www.freertos.org) kernel V10.5.1, ESP-IDF's version | MIT | [`MIT-FreeRTOS.txt`](LICENSES/MIT-FreeRTOS.txt) |
| [wpa_supplicant](https://w1.fi/wpa_supplicant/) | BSD-3-Clause | [`BSD-3-Clause-wpa_supplicant.txt`](LICENSES/BSD-3-Clause-wpa_supplicant.txt) |
| FreeBSD net80211, inside Espressif's binary Wi-Fi library (Espressif's [copyright page](https://github.com/espressif/esp-idf/blob/v5.5.4/docs/en/COPYRIGHT.rst) names it) | BSD-2-Clause | [`BSD-2-Clause-net80211.txt`](LICENSES/BSD-2-Clause-net80211.txt) |
| [FatFs](http://elm-chan.org/fsw/ff/00index_e.html) R0.15 by ChaN | FatFs licence (BSD-style, one clause) | [`FatFs-ChaN.txt`](LICENSES/FatFs-ChaN.txt) |
| [TLSF](https://github.com/mattconte/tlsf) 3.1 by Matthew Conte, the heap allocator | BSD-3-Clause | [`BSD-3-Clause-TLSF.txt`](LICENSES/BSD-3-Clause-TLSF.txt) |
| [cJSON](https://github.com/DaveGamble/cJSON) 1.7.19 (one function, `cJSON_Delete`) | MIT | [`MIT-cJSON.txt`](LICENSES/MIT-cJSON.txt) |
| Xtensa HAL (Tensilica) | MIT | [`MIT-Xtensa-HAL.txt`](LICENSES/MIT-Xtensa-HAL.txt) |
| [newlib](https://sourceware.org/newlib/), the C library (`libc`, `libm`) | The licences collected in its `COPYING.NEWLIB`; each source file names its own | [`newlib-COPYING.NEWLIB.txt`](LICENSES/newlib-COPYING.NEWLIB.txt) |
| GCC runtime libraries (`libgcc`, `libstdc++`) | GPL-3.0-or-later WITH GCC-exception-3.1 | [`LICENSE`](LICENSE) and [`GCC-exception-3.1.txt`](LICENSES/GCC-exception-3.1.txt) |

Espressif's Wi-Fi, PHY and coexistence libraries come as binaries without
source. Their repositories state the licence: "provided under the same license
as the parent esp-idf project - the Apache License 2.0".

### LGPL note

The arduino-esp32 core is LGPL-2.1-or-later and is statically linked into the
images in `flasher/`. The corresponding source is published by Espressif at
<https://github.com/espressif/arduino-esp32>, and the full build recipe needed to
relink AirRadar against a modified core is in
[`firmware/BUILD.md`](firmware/BUILD.md).

---

## Web flasher (served from GitHub Pages)

[`flasher/vendor/esp-web-tools-10.4.0/`](flasher/vendor/esp-web-tools-10.4.0/) is
the unmodified `dist/web` tree of the npm package
[`esp-web-tools`](https://github.com/esphome/esp-web-tools) **10.4.0** (npm
integrity `sha512-3pwkeFFm5Fj7UQo8SJNYK5RXrtNCpq6X9QoI6bMT4GBZWgrJqjn0YvM9ihG74BtMoSFYXfmDtkehuxe50PTMPQ==`),
vendored so the page that holds Web Serial access to a visitor's board runs no
code from a third-party origin. `SHA256SUMS` in that folder pins every file, and
`tools/policy-check.sh` fails if one changes. The bundle is minified and
carries no notices of its own, so its contents are listed here, with the
version ranges `esp-web-tools` 10.4.0 declares:

| Component | Licence | Text |
|---|---|---|
| esp-web-tools 10.4.0 (ESPHome / Nabu Casa) | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt), and `LICENSE` beside the bundle |
| esptool-js ^0.6.0 (Espressif) | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| esptool flasher stubs (Cesanta Software, Espressif), as bundled by esptool-js 0.6.x: the twelve `stub_flasher_*.js` files | GPL-2.0-or-later | [`GPL-2.0-or-later.txt`](LICENSES/GPL-2.0-or-later.txt) |
| improv-wifi-serial-sdk 2.8.0 | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| @material/web ^2.2.0 (Google LLC) | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| lit ^3.2.1, lit-html, lit-element, @lit/reactive-element, @lit/context (Google LLC) | BSD-3-Clause | [`BSD-3-Clause-Lit.txt`](LICENSES/BSD-3-Clause-Lit.txt) |
| pako ^2.1.0 | MIT AND Zlib | [`MIT-Zlib-pako.txt`](LICENSES/MIT-Zlib-pako.txt) |
| atob-lite ^2.0.0 | MIT | [`MIT-atob-lite.txt`](LICENSES/MIT-atob-lite.txt) |
| tslib ^2.8.1 (Microsoft) | 0BSD | [`0BSD-tslib.txt`](LICENSES/0BSD-tslib.txt) |

### The flasher stubs

The flasher stubs are a separate program under GPL-2.0-or-later, not part of
ESP Web Tools' Apache-2.0 code. When an install starts, the page sends one of
them to the board's RAM, and it does the flash writes from there. They are
distributed here in binary form, so their licence text is in `LICENSES/` and
their source is named below.

esptool-js describes them in its
[`src/targets/stub_flasher/README.md`](https://github.com/espressif/esptool-js/blob/v0.6.1/src/targets/stub_flasher/README.md):
"The stub is Copyright 2016 Cesanta Software Limited, 2016-2022 Espressif
Systems (Shanghai) Co. Ltd. and is licensed under GNU General Public License
v2.0 or later". It gives esptool v4.6.1's
[`flasher_stub/`](https://github.com/espressif/esptool/tree/v4.6.1/flasher_stub)
as the source. That README is older than the stubs beside it. Compared byte
for byte:

- the twelve vendored stubs equal the JSON files of esptool-js v0.6.1 (and
  v0.6.0). None is the esptool v4.6.1 stub: eight differ from it, and four
  chips have no stub in that release;
- each equals a release file of
  [`espressif/esptool-legacy-flasher-stub`](https://github.com/espressif/esptool-legacy-flasher-stub),
  the repository the stub's source moved to: nine at
  [v1.3.0](https://github.com/espressif/esptool-legacy-flasher-stub/tree/v1.3.0/flasher_stub)
  (among them `esp32s3.json`, the one this board is sent), ESP32-C5 at
  [v1.11.1](https://github.com/espressif/esptool-legacy-flasher-stub/tree/v1.11.1/flasher_stub),
  ESP32-P4 at
  [v1.10.0](https://github.com/espressif/esptool-legacy-flasher-stub/tree/v1.10.0/flasher_stub)
  and its `rc1` variant at
  [v1.8.0](https://github.com/espressif/esptool-legacy-flasher-stub/tree/v1.8.0/flasher_stub).

The source of each stub is the `flasher_stub/` directory at its tag, linked
above. `stub_flasher.c` at each of those tags carries
`SPDX-License-Identifier: GPL-2.0-or-later`.

### Updating the bundle

To update it, take a release at least 14 days old, check the tarball against
the npm integrity value, copy `package/dist/web/*.js` and `package/LICENSE` into
a new `esp-web-tools-<version>/` folder, regenerate `SHA256SUMS`, and re-run the
flasher test described in [`flasher/README.md`](flasher/README.md).
Then compare the stubs with their upstream again and correct the stub row
above: esptool-js v0.7.1 ships different stubs, which its README says are
"dual licensed under the Apache License Version 2.0 or the MIT license".

---

## Fonts

The `font_*.c` files under `firmware/AirRadar/src/assets/` are glyph data generated
with `lv_font_conv` from the upstream fonts below. **Those generated files remain
under the SIL Open Font License 1.1, not GPL-3.0** — OFL clause 5 requires the
font software to be distributed entirely under the OFL. The GPL covers the rest of
AirRadar.

| Font | Copyright | Licence |
|---|---|---|
| [Inter](https://rsms.me/inter/) | The Inter Project Authors | [`OFL-1.1-Inter.txt`](LICENSES/OFL-1.1-Inter.txt) |
| [JetBrains Mono](https://www.jetbrains.com/lp/mono/) | The JetBrains Mono Project Authors | [`OFL-1.1-JetBrainsMono.txt`](LICENSES/OFL-1.1-JetBrainsMono.txt) |
| [Montserrat](https://github.com/JulietaUla/Montserrat) (via LVGL's built-in symbol fonts) | The Montserrat Project Authors | [`OFL-1.1-Montserrat.txt`](LICENSES/OFL-1.1-Montserrat.txt) |

Neither Inter nor JetBrains Mono declares a **Reserved Font Name**, so naming them
here, in source comments, and in symbols such as `font_hero56` is permitted. The
modified TTFs produced by `pyftfeatfreeze -f tnum` are OFL Modified Versions and
remain OFL.

---

## Map data and imagery

Base map tiles are fetched at runtime from **Esri World Dark Gray Base**
([`server.arcgisonline.com`](https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer))
and rendered on-device; nothing from it is stored in this repository. The
images under `docs/` use the desktop harness's synthetic ground, not map
tiles. (Before v7.3.0 they came from CARTO; the firmware no longer fetches,
draws or credits CARTO tiles, and a map cached by an earlier version is
never shown.)

> Base map: Esri, HERE, Garmin, ©
> [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, and the
> GIS user community

That is the layer's own copyright text, whole. The web console shows it in
its footer, and the panel shows it in Settings › System › About with
"OpenStreetMap data: ODbL" beneath it. Under the scope, whenever an Esri map
is drawn, the panel shows the short form "Esri · (c) OpenStreetMap" on one
line ("(c)": the panel's font has no copyright sign). Both providers' terms
allow that split:

- Esri's attribution guidance for static maps asks for "Esri" on or near the
  map, unobstructed (at minimum the word "Esri" where space is limited), and
  lets the data-source names live in an accessible UI or another accessible
  place such as a credits page
  ([developers.arcgis.com](https://developers.arcgis.com/documentation/esri-and-data-attribution/static-maps/)).
- The OSMF Attribution Guidelines accept "© OpenStreetMap" in a corner of the
  map, readable without interaction, provided the ODbL can be found
  ([osmfoundation.org](https://osmfoundation.org/wiki/Licence/Attribution_Guidelines)).

Neither sets a size; legibility is what counts, and the panel is read from
under a metre.

OpenStreetMap data is licensed under the
[Open Database License (ODbL)](https://opendatacommons.org/licenses/odbl/). If you
redistribute rendered tiles or screenshots containing them, that attribution
travels with them.

---

## Runtime data sources

These are queried over the network at runtime. No data from them is redistributed
in this repository, but each has its own terms:

| Service | Used for |
|---|---|
| Your own readsb / tar1090 feeder | Aircraft positions (primary) |
| [adsb.lol](https://www.adsb.lol) | Aircraft positions (fallback). Contains information from adsb.lol, which is made available under the [Open Database License (ODbL) 1.0](https://opendatacommons.org/licenses/odbl/1-0/). AirRadar displays it and stores none of it |
| [adsbdb](https://www.adsbdb.com) | Airline names and routes. adsbdb's [README](https://github.com/mrjackwills/adsbdb) says: "The flight route data is the work of David Taylor, Edinburgh and Jim Mason, Glasgow, and may not be copied, published, or incorporated into other databases without the explicit permission of David J Taylor, Edinburgh." AirRadar holds up to 192 routes in RAM until a reboot or eviction, shows them, and serves them to you in `/api/state`. If you copy them from there into a database or publish them, that condition is yours to meet |
| [Open-Meteo](https://open-meteo.com) | Weather |
| open-notify | ISS position |
| [esp32flight-logos](https://github.com/theqkash/esp32flight-logos) | Airline logo bitmaps, fetched on demand (optional layer) |

### Airline logos — provenance and status

The optional logo layer fetches bitmaps at runtime from
[esp32flight-logos](https://github.com/theqkash/esp32flight-logos), which aggregates
from [Jxck-S/airline-logos](https://github.com/Jxck-S/airline-logos) and
[sexym0nk3y/airline-logos](https://github.com/sexym0nk3y/airline-logos), themselves
produced by a scraper. **None of those repositories declares a licence, and none of
them holds rights in the artwork** — the marks belong to the airlines. No permission is
granted by this project, and none was received from any link in that chain. The
attribution here is honesty about where the files come from, not a claim of licence.

Images are never redistributed by this repository: nothing is committed to the tree and
nothing is bundled into the flasher images. They are fetched by the end user's device at
runtime and cached only on that device.

When no logo is available — general aviation, cargo, private operators, and any carrier
absent from the pack — the operator tile falls back to the ICAO code drawn in the
airline's brand colour (`src/ui/brandcolor.cpp`). A colour is a fact, not a
copyrightable work, so that path reproduces nothing.

If you own a mark shown here and want it removed, open an issue.

Airline names, liveries and logos are the trademarks of their respective airlines.
They are displayed for identification only; no endorsement or affiliation is
implied, and no trademark licence is granted by this project.

---

## Origin

AirRadar v1 began in July 2026 as a port of Mirko Pavleski's CrowPanel ADS-B radar
project, published under GPL-3.0-or-later. The codebase has since been rewritten
several times and v7 shares no code with it, but AirRadar is released under
GPL-3.0-or-later in keeping with that origin.
