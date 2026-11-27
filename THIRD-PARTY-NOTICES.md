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
| ESP-IDF, mbedTLS and related Espressif components | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |

All of the above are compatible with GPL-3.0-or-later. Note that the Apache-2.0
components are compatible with GPL **version 3 only** — this project cannot be
distributed under GPL-2.0.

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
| esptool-js ^0.6.0 (Espressif), including its stub flasher images | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| improv-wifi-serial-sdk 2.8.0 | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| @material/web ^2.2.0 (Google LLC) | Apache-2.0 | [`Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| lit ^3.2.1, lit-html, lit-element, @lit/reactive-element, @lit/context (Google LLC) | BSD-3-Clause | [`BSD-3-Clause-Lit.txt`](LICENSES/BSD-3-Clause-Lit.txt) |
| pako ^2.1.0 | MIT AND Zlib | [`MIT-Zlib-pako.txt`](LICENSES/MIT-Zlib-pako.txt) |
| atob-lite ^2.0.0 | MIT | [`MIT-atob-lite.txt`](LICENSES/MIT-atob-lite.txt) |
| tslib ^2.8.1 (Microsoft) | 0BSD | [`0BSD-tslib.txt`](LICENSES/0BSD-tslib.txt) |

To update it, take a release at least 14 days old, check the tarball against
the npm integrity value, copy `package/dist/web/*.js` and `package/LICENSE` into
a new `esp-web-tools-<version>/` folder, regenerate `SHA256SUMS`, and re-run the
flasher test described in [`flasher/README.md`](flasher/README.md).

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
| [adsbdb](https://www.adsbdb.com) | Airline names and routes |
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
