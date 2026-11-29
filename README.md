<div align="center">

# AirRadar

**A real-time ADS-B air-traffic radar for the Waveshare 7-inch ESP32-S3 touchscreen,
installed from your browser in one click.**

ADS-B is the position report that aircraft broadcast and a small USB radio receiver
picks up. Point AirRadar at your own receiver and it draws the sky above your house.
No cloud account. No API key for the aircraft data. No companion app.

[![release](https://img.shields.io/github/v/release/MrRonco/AirRadar?style=flat-square&color=54dcee)](https://github.com/MrRonco/AirRadar/releases/latest) [![install](https://img.shields.io/badge/install-one--click%20web%20flasher-6a5acd?style=flat-square)](https://mrronco.github.io/AirRadar/flasher/) [![board](https://img.shields.io/badge/board-Waveshare%20ESP32--S3--Touch--LCD--7-6a5acd?style=flat-square)](docs/HARDWARE.md) [![license](https://img.shields.io/badge/license-GPL--3.0--or--later-ffc061?style=flat-square)](LICENSE) [![coffee](https://img.shields.io/badge/buy%20me%20a%20coffee-mrronco-6a5acd?style=flat-square&logo=buymeacoffee&logoColor=white)](https://www.buymeacoffee.com/mrronco)

<img src="docs/img/panel.png" width="800" alt="AirRadar's main screen: twenty altitude-coloured aircraft on a radar disc around London Heathrow; on the left, weather, the in-range count and an hour's sparkline; on the right, a pinned Qantas 787-9, Perth to London, with its instruments">

<sub>Rendered by the firmware's own UI code in the <a href="desktop/README.md">desktop harness</a>, on invented
traffic around a public demo location (London Heathrow) and a synthetic stand-in for the map. A capture
of a real panel, with its clock and distances, is enough to find the receiver, so none is published.</sub>

**[Install](#quick-start) · [What you need](#hardware) · [Screens](#screens) · [Update](docs/INSTALL.md#updating-an-installed-device) · [Web console](#the-web-console) · [Troubleshooting](#troubleshooting) · [How it works](#how-it-works) · [All docs](docs/README.md)**

</div>

## Quick start

1. **Get the board:** a Waveshare ESP32-S3-Touch-LCD-7 ([details and where to buy](#hardware)).
2. **Install:** open the [web flasher](https://mrronco.github.io/AirRadar/flasher/) in
   desktop Chrome or Edge, plug in USB-C and press **Install**. It is for a first install
   only, because it erases the settings.
3. **Set it up on the panel:** Wi-Fi, then your location, then two screens you can skip:
   a Web & API password and your feeder's `aircraft.json` URL ([First boot](docs/INSTALL.md#first-boot)). The
   feeder is the software on your receiver, such as readsb or tar1090. No feeder? It
   shows the sky from adsb.lol instead, for about an hour a day ([why](#data-sources)).
4. **Set the Web & API password** if you skipped it (Settings › Network): until one is
   set, the console at `http://airradar.local/` refuses updates and network changes. It is
   plain HTTP, so use it only on a network you trust ([why](docs/WEB_CONSOLE.md#access-and-the-web--api-password)). Later updates are the
   signed `airradar-ota.bin` from [Releases](https://github.com/MrRonco/AirRadar/releases),
   installed over the network ([Updating](docs/INSTALL.md#updating-an-installed-device)).

## What it does

AirRadar turns a Waveshare 7-inch ESP32-S3 touch panel into a standalone radar scope.
It polls **your own ADS-B receiver** every two seconds, dead-reckons every target between
polls so the picture stays smooth, and enriches what it sees from a handful of keyless
public APIs — airline, route, airframe, weather. It is a finished appliance, not a demo
sketch: provisioning, network config, OTA updates, a web console, Home Assistant
integration and a persistent map cache all live on the device. It is **not for
navigation or safety use** ([Disclaimer](#disclaimer)).

| | |
|---|---|
| **Feeder-first** | Reads `aircraft.json` from any readsb/tar1090 feeder (adsb.im, PiAware, dump1090-fa) at 2 s. Falls back to adsb.lol when the feeder cannot be reached, for as long as adsb.lol's daily limit allows, and snaps back on its own. |
| **It never stops moving** | Targets are dead-reckoned from heading and ground speed between polls. Lose a report and the glyph goes translucent and *coasts* along its last vector before dropping at 60 s. |
| **Reads at a glance** | Glyph colour encodes altitude band, glyph size encodes proximity, a white ring marks selection, a square marks military, `[brackets]` mark your watchlist. **Red is reserved for emergency squawks** — 7500, 7600, 7700 — and nothing else uses it. |
| **Real base map** | Esri World Dark Gray Base tiles, keyless, stitched on-device into one 800×480 image behind the whole screen, dimmed outside your coverage radius so the disc still reads as the instrument. See [Data sources](#data-sources). |
| **Knows the flight** | Airline logo and name, origin → destination, airframe type, registration and year — resolved lazily and cached in RAM (24 logos, 192 routes), so each is fetched once, and again only after a reboot or once the cache has made room for newer ones. |
| **Says what is coming toward you** | `NEAREST` is not just a distance. Closing traffic reads `9 KM IN 3 MIN`; anything on its way out reads `OUTBOUND`. Computed from data already on the wire — no network, no extra fetch. |
| **Remembers the last hour** | A sparkline of aircraft-in-range per minute, so "is this busy or quiet?" has an answer. 60 bytes of RAM, repainted once a minute, nothing written to flash. |
| **Says when it does not know** | Coasted positions are marked, a departed pin stops reporting `LIVE`, an unsynced clock says `SYNCING` rather than a plausible time, and a capped track list says `OF 57`. |
| **Locked down by default** | Nothing that changes what the device runs or where it connects works from the network until you set a password on the panel. Firmware updates must be signed, and they roll back on their own if the new version fails to start. The console is plain HTTP, so use it only on a network you trust ([details](docs/WEB_CONSOLE.md#access-and-the-web--api-password)). Feed, route, tile and logo data is validated before it is used. |
| **Runs headless too** | JSON API, Prometheus metrics, live screenshot endpoint, MQTT with Home Assistant auto-discovery, and signed OTA firmware updates over the network. |

## Hardware

One board. Nothing to solder, nothing to wire, no enclosure required to get started.
Everything runs on a single **Waveshare ESP32-S3-Touch-LCD-7 (Rev 1.2)** — a 7-inch
capacitive touchscreen with the microcontroller already on the back of the panel. It
arrives as one assembled unit. Plug in USB-C and it boots. Prices vary by seller and
change often.

> **Paid link:** as an Amazon Associate I earn from qualifying purchases, so I receive a
> small commission if you buy through the link below. The price you pay is the same.
>
> **[Buy the board on Amazon.ca →](https://link.amazon/B03ZNSVCZ)**
>
> <sub>Prefer not to use a paid link, or outside Canada? The board is sold directly by
> [Waveshare](https://www.waveshare.com/esp32-s3-touch-lcd-7.htm) and through the usual
> distributors.</sub>

- **You also need** a USB-C cable and a 5 V supply (about 500 mA). A stand is optional.
- **Plan on an ADS-B receiver on your LAN.** Without one the panel runs on adsb.lol,
  whose 500 requests a day without a key last it about 67 minutes
  ([why](#data-sources)). A Raspberry Pi running [adsb.im](https://adsb.im) with an
  RTL-SDR dongle is the usual pairing.
- **The backlight is on/off only**, so night mode turns the panel off rather than
  dimming it.

The spec table, why this board, every quirk and the pin map are in
**[docs/HARDWARE.md](docs/HARDWARE.md)**.

## Screens

<p align="center"><img src="docs/img/panel-emergency.png" width="700" alt="The same display with an emergency: Air Canada 337 squawking 7600 drawn as a red glyph, an alert strip in the Overview card reading 7600 RADIO, and a red squawk value in the Selected card, while every other target keeps its altitude colour"></p>

**Red is reserved for emergencies.** A squawk of 7600 is radio failure, and it is the one
condition that overrides the altitude palette: red glyph, red squawk value and an alert
strip that names it. **Tap any target** to pin it, **tap `?`** for the legend, and
**the gear** opens settings: four tabs, nothing to scroll, and after first boot nothing
needs a computer. Every screen is in **[docs/SCREENS.md](docs/SCREENS.md)**.

## Install and update

[Quick start](#quick-start) is the whole install, and
**[docs/INSTALL.md](docs/INSTALL.md)** has each step, the first-boot screens included.
**Update** over the network, never with the web flasher, which writes a first-install
image and erases every setting: upload the signed `airradar-ota.bin` from the
[latest release](https://github.com/MrRonco/AirRadar/releases/latest) in the web
console's **Firmware** section and keep the panel powered until it has been back on
Wi-Fi for about 15 s ([the steps](docs/INSTALL.md#updating-an-installed-device)).
**Build from source** with [`firmware/BUILD.md`](firmware/BUILD.md): a build of your
own is unsigned, so it goes on over USB. **Never flash the root `AirRadar.ino`:** it is
the legacy v6 sketch, kept as a reference, and its web console has no authentication.

## The web console

Open `http://airradar.local/` from anything on the network: a live status strip, a
traffic table, a mirror of the panel and every setting, over a JSON API, Prometheus
metrics, a live screenshot endpoint and MQTT with Home Assistant auto-discovery:

```bash
curl -s -u admin http://airradar.local/api/state | jq '.flights[0]'
```

Everything sits behind HTTP Basic auth (`admin` + your **Web & API password**) once a
password is set. The first password can only be set on the touchscreen, and until one
is set the console refuses every change to what the device runs or where it connects.
It is plain HTTP, with no TLS, so use it only on a network you trust. A screenshot, the
access model, every endpoint, Home Assistant and each `/metrics` series are in
**[docs/WEB_CONSOLE.md](docs/WEB_CONSOLE.md)**.

## Data sources

The aircraft data, routes, weather, logos and ISS position are all keyless and free.
The base map needs no key either: see the note below the table.

**What leaves the device.** AirRadar has no account, no telemetry and no server of its
own, so the project receives nothing from your panel. The panel contacts these services
directly, and the last column is what each request carries:

| Source | Used for | Cadence | What it receives |
|---|---|---|---|
| Your feeder (readsb/tar1090) | Aircraft — **primary** | 2 s | Nothing about you: with your own feeder, the aircraft data path is your antenna to your panel |
| [adsb.lol](https://www.adsb.lol) | Aircraft — fallback when the feeder is unreachable. Contains information from adsb.lol, which is made available under the [Open Database License (ODbL) 1.0](https://opendatacommons.org/licenses/odbl/1-0/). While it is the source, the panel shows `ADS-B: adsb.lol, ODbL` above the Overview card and the web console footer carries the full notice | 8 s | Your coordinates to four decimals (about 11 m) and your range, only while the fallback is in use |
| [adsbdb](https://www.adsbdb.com) | Airline name, origin → destination | Lazy, cached in RAM (192 callsigns) until a reboot or eviction | The callsign of an aircraft in range |
| [Open-Meteo](https://open-meteo.com) | Local conditions and wind | ~15 min | Your coordinates to four decimals (about 11 m) |
| [Esri World Dark Gray Base](https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer) | Dark base map tiles, keyless. Credit: Esri, HERE, Garmin, © OpenStreetMap contributors, and the GIS user community (the layer's own copyright text). The panel shows "Esri · (c) OpenStreetMap" under the scope and the whole text in Settings › System › About; the web console footer shows the whole text | Once per {lat, lon, range}, cached to flash | Requests for the 15 map tiles around your location, which reveal your approximate area |
| [esp32flight-logos](https://github.com/theqkash/esp32flight-logos) | Airline logos — *on by default, no licence granted*; fetched from a pinned commit | On demand, cached in RAM (24 slots) until a reboot or eviction | The airline code of an aircraft in range; the request goes to GitHub |
| [open-notify](http://open-notify.org) | ISS overhead | 15 s | Nothing about you |

Your feeder is normally on your LAN, and it is always fetched over plain HTTP. The six
services below it are on the internet, so each also sees your public IP address:
open-notify over plain HTTP, the other five over HTTPS, which encrypts the request but,
as built, does not verify the server's certificate. Requests to adsb.lol and Esri carry
a User-Agent naming AirRadar, its version and this repository; all others carry the
HTTP library's default. The clock comes over NTP from `pool.ntp.org` and
`time.nist.gov`. Weather, the ISS and the base map switch off in Settings › Display;
the **Airline logos** switch hides the logos, but v7.3.0 still fetches them.

**The adsb.lol fallback has a daily limit.** It runs only when your feeder cannot be
reached or answers with an error; a feeder whose answer the panel cannot read is
reported on `/metrics`, never sent to the cloud instead. adsb.lol is a free,
community-run service that allows 500 requests a day per IP address without a key and
answers HTTP 429 over that ([its API page](https://www.adsb.lol/docs/open-data/api/),
checked 2026-11-28). At one request every 8 s the panel makes 500 in about 67 minutes.
In testing for v7.3.0 it answered **HTTP 429** after about an hour of continuous use,
and was still refusing about five hours after the panel had stopped asking. That fits
the published limit, which makes it the likely cause; the panel's own count was not
measured. Until adsb.lol lets the panel back in, the cloud view is dark. A slower
cadence and `Retry-After` are planned for v7.4.

> [!NOTE]
> **v7.3.0 moved the base map from CARTO to Esri.** CARTO's raster basemaps now
> require an API key, and keyless requests get the same *"API KEY REQUIRED"* image for
> every tile. Esri World Dark Gray Base is keyless. If a tile host ever answers with a
> stand-in instead of a map (Esri's is a light-grey *"Map data not yet available"*
> tile), the firmware refuses it, never draws it and never caches it, and `/metrics`
> reads `airradar_map_status{reason="provider_placeholder"}`. It retries with a
> backoff that grows to once an hour; meanwhile the scope draws on a plain dark ground.

## Troubleshooting

| Symptom | What to check |
|---|---|
| The flasher says *No serial data received* | Flip the board's **UART slide switch** and try again. |
| Touch does nothing | This board sample latches the GT911 at 0x14: set `TOUCH_I2C_ADDR` in `firmware/AirRadar/src/hal/hal_display.cpp` and flash that build over USB. |
| The Overview status reads `CLOUD · …`, not `LOCAL` or your feeder's name | The panel cannot reach your feeder. Check the feeder URL (Settings › Network › Feeder): on an adsb.im Pi, tar1090 is on port **8080** at `/data/aircraft.json`, and port 80 is its config app. A feeder on another VLAN needs a firewall pass rule to that port. `POST /api/probe` (needs the password) runs the fetch from the device and says which it is. |
| `FEED · <reason>` in amber | The feeder answered, but its body could not be read. `airradar_feed_last_parse_error` in `/metrics` names the reason. |
| The cloud view goes dark after about an hour | adsb.lol is refusing the panel (**HTTP 429**, `airradar_cloud_last_failure{reason="http_status"}`), most likely because it has used adsb.lol's 500 requests a day without a key. The panel backs off by itself ([Data sources](#data-sources)); your own feeder avoids it. |
| No map, only a plain dark ground | `airradar_map_status{reason="..."}` in `/metrics` says why ([reference](docs/WEB_CONSOLE.md#metrics)). |
| A *WEB CONSOLE OPEN* banner, and the console refuses changes | Set a Web & API password on the panel: Settings › Network › Web password. |
| `/update` answers 403, 409 or 500 | 403: no password is set yet. 409: the last update is still on probation, so retry in a minute. 500: the image is not the signed `airradar-ota.bin` (a build of your own goes on over USB). |

More for the feeder and network side is in
[`docs/HARDWARE.md`](docs/HARDWARE.md#network-example-setup--adapt-to-yours), and for a
build of your own in [`docs/INSTALL.md`](docs/INSTALL.md#from-source).

## How it works

```mermaid
flowchart LR
  radio["Antenna and USB radio"] --> feeder["Your feeder<br>readsb / tar1090"]
  feeder -- "aircraft.json, every 2 s" --> panel["AirRadar panel"]
  lol[("adsb.lol")] -. "fallback, when the feeder cannot be reached" .-> panel
  apis[("adsbdb · Open-Meteo · Esri · logo pack · open-notify")] -. "routes, weather, map, logos, ISS" .-> panel
  browser["Your browser"] -- "web console and API" --> panel
  panel -- "MQTT" --> ha["Your broker and Home Assistant"]
```

Inside the panel, one loop owns the display, the tracks and the settings, and short-lived
network tasks hand it their results. The architecture, the bugs that shaped it and the
repo layout are in **[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)**; the rules those
bugs left behind are in [`CLAUDE.md`](CLAUDE.md). What comes next (v7.4, the platform
release) is in [`docs/ROADMAP.md`](docs/ROADMAP.md), what each version changed in
[`CHANGELOG.md`](CHANGELOG.md), and its story in [`docs/HISTORY.md`](docs/HISTORY.md).

## Built with Claude

This project was developed with **[Claude Code](https://claude.com/claude-code)**
(Anthropic) doing most of the implementation, against real hardware in a tight loop:
flash the board, pull the panel over `GET /screen.bmp`, read `GET /metrics`, compare,
fix, repeat. The diagnostic endpoints exist because of that loop: they let the firmware
be debugged by something that cannot physically look at the screen. It was not magic:
four hypotheses for the internal-heap drain were confidently wrong, and each is written
down in [`docs/V7_PORT.md`](docs/V7_PORT.md) so nobody retries it. Every rule in
[`CLAUDE.md`](CLAUDE.md), the working context file for that collaboration, cost a real
debugging session or a review finding, so start there if you are porting to similar
hardware. Design direction, hardware decisions, priorities and the final call on every
change were the author's.

## Contributing and security

Contributions are welcome: start at [`CONTRIBUTING.md`](CONTRIBUTING.md); the
[code of conduct](CODE_OF_CONDUCT.md) applies. Report a security problem privately, as
[`SECURITY.md`](SECURITY.md) describes, never in a public issue. v7.3.0 was reviewed by
separate Claude Code review sessions that did not build the code, which is not a
third-party audit: [what they found](docs/security/v7.3.0-review.md).

## Support

If AirRadar puts the sky above your house on your desk, you can buy me a coffee.

<a href="https://www.buymeacoffee.com/mrronco"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" width="217" height="60"></a>

## Credits

Inspired by Mirko Pavleski's CrowPanel ADS-B radar, which was the starting point for v1
in July 2026. Nothing of that codebase remains — v7 is a ground-up LVGL application for
different hardware — but AirRadar is released under the GPL in keeping with that origin.
See [`docs/HISTORY.md`](docs/HISTORY.md) for the whole arc, wrong turns included.

Aircraft data from your own receiver and [adsb.lol](https://www.adsb.lol); the fallback
contains information from adsb.lol, which is made available under the
[Open Database License (ODbL) 1.0](https://opendatacommons.org/licenses/odbl/1-0/).
Routes from [adsbdb](https://www.adsbdb.com). Weather from
[Open-Meteo](https://open-meteo.com). Base map: Esri, HERE, Garmin, ©
[OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, and the
GIS user community
([World Dark Gray Base](https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer)).
Airline logos are a layer that is on by default, fetched at runtime from
[esp32flight-logos](https://github.com/theqkash/esp32flight-logos) by
[theqkash](https://github.com/theqkash), which aggregates from
[Jxck-S/airline-logos](https://github.com/Jxck-S/airline-logos) and
[sexym0nk3y/airline-logos](https://github.com/sexym0nk3y/airline-logos). The marks
belong to the airlines; see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
Type is [Inter](https://rsms.me/inter/) and
[JetBrains Mono](https://www.jetbrains.com/lp/mono/).

Built on real hardware by [Franco Raso](https://github.com/MrRonco), with a great deal
of measuring.

## Disclaimer

AirRadar is a hobby project, provided **as is, with no warranty** and no liability to
the extent the law allows (sections 15 and 16 of the [GPL](LICENSE)).

- **Not for navigation or safety use.** It shows ADS-B data as your receiver or adsb.lol
  reports it, with gaps, delays and errors, and it estimates each position between
  reports and for up to 60 s after the last one (the `~` callsigns). It is not certified
  for, and must not be used for, navigation, air traffic control, collision avoidance or
  any safety-of-life purpose. Emergency squawks on the panel and in Home Assistant are
  informational, not an alerting service.
- **Hardware is at your own risk.** You buy, power and mount the board yourself. Use a
  USB supply that meets your local safety standards. If you fit a cell to the board's
  battery header, follow the cell maker's instructions. The web installer erases the
  board.
- **Radio rules are yours to check.** AirRadar receives no ADS-B itself: it reads a
  feeder you run, or adsb.lol. Receiving and passing on radio transmissions is regulated
  in many countries, so check your local rules before you run a receiver.

## License

**[GPL-3.0-or-later](LICENSE)** — Copyright © 2026 Franco Raso.

Use it, modify it, build on it, sell hardware with it. If you give anyone a copy (the
source or a binary, changed or not), you must pass on the same freedoms. That means
the GPL text, the copyright notices, and the complete source for what you
distributed, under GPL-3.0-or-later. If you sell a consumer device with it installed,
the buyer must also be able to install their own build (GPL §6, "Installation
Information"). See [LICENSE](LICENSE) for the exact terms.

AirRadar is free software: you can redistribute it and/or modify it under the terms of
the GNU General Public License as published by the Free Software Foundation, either
version 3 of the License, or (at your option) any later version. It is distributed in
the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General
Public License for more details.

Third-party components keep their own terms, listed in
**[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)** and [`LICENSES/`](LICENSES/): the
generated `font_*.c` glyph data, for one, stays under the SIL Open Font License 1.1.

Map imagery the firmware draws is Esri World Dark Gray Base: Esri, HERE, Garmin, ©
[OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, and the GIS user
community. The web console footer and the panel's About card show that whole credit, the
scope shows "Esri · (c) OpenStreetMap", and the credit travels with any redistribution. The images in
`docs/img/` use the desktop harness's synthetic ground, not Esri tiles.

**Trademarks.** AirRadar is an independent hobby project. It is not affiliated with,
sponsored or endorsed by Waveshare, Espressif Systems, Esri, adsb.lol, Open-Meteo, Home
Assistant or the Open Home Foundation, Amazon, Anthropic, or any airline. Product and
company names, airline names, liveries and logos are trademarks of their respective
owners and are used only to identify them. Claude is a trademark of Anthropic, PBC.
