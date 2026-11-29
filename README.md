<div align="center">

# AirRadar

**A real-time ADS-B air-traffic radar for the Waveshare 7-inch ESP32-S3 touchscreen,
installed from your browser in one click.**

No cloud account. No API key for the aircraft data. No companion app. Point it at your
own receiver and it draws the sky above your house on a 7-inch panel.

[![release](https://img.shields.io/github/v/release/MrRonco/AirRadar?style=flat-square&color=6fc7d8)](https://github.com/MrRonco/AirRadar/releases/latest) [![install](https://img.shields.io/badge/install-one--click%20web%20flasher-6a5acd?style=flat-square)](https://mrronco.github.io/AirRadar/flasher/) [![board](https://img.shields.io/badge/board-Waveshare%20ESP32--S3--Touch--LCD--7-6a5acd?style=flat-square)](docs/HARDWARE.md) [![license](https://img.shields.io/badge/license-GPL--3.0--or--later-ffc061?style=flat-square)](LICENSE) [![coffee](https://img.shields.io/badge/buy%20me%20a%20coffee-mrronco-6a5acd?style=flat-square&logo=buymeacoffee&logoColor=white)](https://www.buymeacoffee.com/mrronco)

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
3. **Set it up on the panel:** Wi-Fi, then your location, then, optionally, a Web & API
   password and your feeder's `aircraft.json` URL ([First boot](docs/INSTALL.md#first-boot)). No feeder?
   It shows the sky from adsb.lol instead.
4. **Set a Web & API password** (Settings › Network) before you use the console at
   `http://airradar.local/` for updates or network changes. The console is plain HTTP,
   so use it only on a network you trust ([why](docs/WEB_CONSOLE.md#access-and-the-web--api-password)). Later updates are the
   signed `airradar-ota.bin` from [Releases](https://github.com/MrRonco/AirRadar/releases),
   installed over the network ([Updating](docs/INSTALL.md#updating-an-installed-device)).

## What it does

AirRadar turns a Waveshare 7-inch ESP32-S3 touch panel into a standalone radar scope.
It polls **your own ADS-B receiver** every two seconds, dead-reckons every target between
polls so the picture stays smooth, and enriches what it sees from a handful of keyless
public APIs — airline, route, airframe, weather. It is a finished appliance, not a demo
sketch: provisioning, network config, OTA updates, a web console, Home Assistant
integration and a persistent map cache all live on the device.

| | |
|---|---|
| **Feeder-first** | Reads `aircraft.json` from any readsb/tar1090 feeder (adsb.im, PiAware, dump1090-fa) at 2 s. Falls back to adsb.lol when the feeder cannot be reached, and snaps back on its own. |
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
arrives as one assembled unit — roughly US$50–70 depending on the seller at the time of
writing. Plug in USB-C and it boots.

> **[Buy the board on Amazon →](https://link.amazon/B03ZNSVCZ)** (Amazon.ca)
>
> **As an Amazon Associate I earn from qualifying purchases.** That link is an affiliate
> link: it costs you nothing extra and helps fund this project.
>
> <sub>Outside Canada, or if you would rather not use an affiliate link, the board is sold
> directly by [Waveshare](https://www.waveshare.com/esp32-s3-touch-lcd-7.htm) and through
> the usual distributors.</sub>

- **You also need** a USB-C cable and a 5 V supply (about 500 mA). A stand is optional.
- **An ADS-B receiver on your LAN** is optional. Without one it runs entirely on
  adsb.lol. A Raspberry Pi running [adsb.im](https://adsb.im) with an RTL-SDR dongle is
  the usual pairing.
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

With your own feeder, the aircraft data path is your antenna to your panel. Your
coordinates do leave the device in two places: the weather query, and the
adsb.lol fallback, which asks for the aircraft around your position. The
fallback runs only when your feeder cannot be reached or answers with an error. A
feeder that answers but sends something the panel cannot read is reported on
`/metrics` and never sent to the cloud instead.
While the fallback is in use, the panel shows `ADS-B: adsb.lol, ODbL` above the
Overview card and the web console footer carries adsb.lol's full ODbL notice. The
credit follows the last source that supplied aircraft, so it stays up while those
aircraft coast or go stale, and clears at the next good feeder poll.

| Source | Used for | Cadence |
|---|---|---|
| Your feeder (readsb/tar1090) | Aircraft — **primary** | 2 s |
| [adsb.lol](https://www.adsb.lol) | Aircraft — fallback when the feeder is unreachable. Contains information from adsb.lol, which is made available under the [Open Database License (ODbL) 1.0](https://opendatacommons.org/licenses/odbl/1-0/) | 8 s |
| [adsbdb](https://www.adsbdb.com) | Airline name, origin → destination | Lazy, cached in RAM (192 callsigns) until a reboot or eviction |
| [Open-Meteo](https://open-meteo.com) | Local conditions and wind | ~15 min |
| [Esri World Dark Gray Base](https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer) | Dark base map tiles, keyless. Credit: Esri, HERE, Garmin, © OpenStreetMap contributors, and the GIS user community (the layer's own copyright text). The panel shows "Esri · (c) OpenStreetMap" under the scope and the whole text in Settings › System › About; the web console footer shows the whole text | Once per {lat, lon, range}, cached to flash |
| [esp32flight-logos](https://github.com/theqkash/esp32flight-logos) | Airline logos — *optional layer, no licence granted*; fetched from a pinned commit | On demand, cached in RAM (24 slots) until a reboot or eviction |
| [open-notify](http://open-notify.org) | ISS overhead | 15 s |

The 8 s fallback interval is **API courtesy** — adsb.lol is a free, community-run
service, so please do not tighten it. If adsb.lol itself is failing, the panel waits
8 s before trying again, then doubles the wait up to 5 minutes: about 17 attempts in
the first hour of an outage, and at most 12 an hour after that. (Until v7.3.0 the
fallback was airplanes.live, which now refuses keyless requests.) Your own feeder is
polled at 2 s because it is yours.

Even at 8 s, adsb.lol rate-limits a panel that stays on the fallback: in testing for
v7.3.0 it answered **HTTP 429** after about an hour of continuous use, and was still
refusing about five hours after the panel had stopped asking. The backoff above
handles that without harm, but the cloud view goes dark until adsb.lol lets the panel
back in. A slower cloud cadence and support for `Retry-After` are planned for v7.4.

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
| The cloud view goes dark after about an hour | adsb.lol is rate-limiting the panel (**HTTP 429**, `airradar_cloud_last_failure{reason="http_status"}`). The panel backs off by itself ([Data sources](#data-sources)); your own feeder avoids it. |
| No map, only a plain dark ground | `airradar_map_status{reason="..."}` in `/metrics` says why ([reference](docs/WEB_CONSOLE.md#metrics)). |
| A *WEB CONSOLE OPEN* banner, and the console refuses changes | Set a Web & API password on the panel: Settings › Network › Web password. |
| `/update` answers 403, 409 or 500 | 403: no password is set yet. 409: the last update is still on probation, so retry in a minute. 500: the image is not the signed `airradar-ota.bin` (a build of your own goes on over USB). |

More for the feeder and network side is in
[`docs/HARDWARE.md`](docs/HARDWARE.md#network-example-setup--adapt-to-yours), and for a build of your own in
[`docs/INSTALL.md`](docs/INSTALL.md#from-source).

## How it works

`loop()` on core 1 owns everything mutable: all LVGL calls, the track array and NVS.
Network runs as short-lived tasks on core 0 that write into pending buffers under a
lock, so no network task ever touches a track or an LVGL object. Rendering is
event-driven: every widget write is change-cached, because the RGB panel's DMA already
takes most of the PSRAM bus. The architecture, the bugs that shaped it and the repo
layout are in **[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)**; the rules those bugs
left behind are in [`CLAUDE.md`](CLAUDE.md).

## Roadmap

Next is v7.4, the platform release: [`docs/ROADMAP.md`](docs/ROADMAP.md) has it, what
is parked and what is known to be unsolved. Each version's story is in
[`docs/HISTORY.md`](docs/HISTORY.md).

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
Airline logos are an optional layer fetched at runtime from
[esp32flight-logos](https://github.com/theqkash/esp32flight-logos) by
[theqkash](https://github.com/theqkash), which aggregates from
[Jxck-S/airline-logos](https://github.com/Jxck-S/airline-logos) and
[sexym0nk3y/airline-logos](https://github.com/sexym0nk3y/airline-logos). The marks
belong to the airlines; see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
Type is [Inter](https://rsms.me/inter/) and
[JetBrains Mono](https://www.jetbrains.com/lp/mono/).

Built on real hardware by [Franco Raso](https://github.com/MrRonco), with a great deal
of measuring.

## License

**[GPL-3.0-or-later](LICENSE)** — Copyright © 2026 Franco Raso.

Use it, modify it, build on it, sell hardware with it. The one condition: if you
distribute a modified version, you publish your source under the same licence and keep
the attribution. Credit is not a courtesy here, it is the licence.

Third-party components keep their own terms, listed in
**[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)** and [`LICENSES/`](LICENSES/): the
generated `font_*.c` glyph data, for one, stays under the SIL Open Font License 1.1.

Map imagery the firmware draws is Esri World Dark Gray Base: Esri, HERE, Garmin, ©
[OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, and the GIS user
community. The web console footer and the panel's About card show that whole credit, the
scope shows "Esri · (c) OpenStreetMap", and the credit travels with any redistribution. The images in
`docs/img/` use the desktop harness's synthetic ground, not Esri tiles.
