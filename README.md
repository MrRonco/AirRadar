<div align="center">

# AirRadar

**A real-time ADS-B air-traffic radar that runs entirely on an ESP32-S3 touchscreen.**

No cloud account. No API key for the aircraft data. No companion app. Point it at your
own receiver and it draws the sky above your house on a 7-inch panel.

[![firmware](https://img.shields.io/badge/firmware-v7.3.0-6fc7d8?style=flat-square)](docs/HISTORY.md) [![platform](https://img.shields.io/badge/ESP32--S3-16MB%20%2F%208MB%20PSRAM-9b8ce0?style=flat-square)](docs/HARDWARE.md) [![ui](https://img.shields.io/badge/LVGL-8.3.11-ffc061?style=flat-square)](https://lvgl.io) [![data](https://img.shields.io/badge/aircraft%20data-no%20API%20key-6fc7d8?style=flat-square)](#data-sources) [![install](https://img.shields.io/badge/install-one--click%20web%20flasher-9b8ce0?style=flat-square)](https://mrronco.github.io/AirRadar/flasher/) [![license](https://img.shields.io/badge/license-GPL--3.0--or--later-ffc061?style=flat-square)](LICENSE) [![coffee](https://img.shields.io/badge/buy%20me%20a%20coffee-mrronco-9b8ce0?style=flat-square&logo=buymeacoffee&logoColor=white)](https://www.buymeacoffee.com/mrronco)

<img src="docs/img/panel.png" width="800" alt="AirRadar main screen: a dark base map under a coverage disc ringed by a graduated bearing bezel, twenty aircraft around London Heathrow with their callsigns, low arrivals in amber clustered near the centre, a coasting callsign prefixed with a tilde, a full hour of traffic history as a sparkline in the left card, and a Qantas 787-9 pinned in the right-hand card with its Perth to London route and a live instrument grid">

<sub>Rendered by the firmware's own UI code in the <a href="desktop/README.md">desktop harness</a>,
on synthetic traffic around a public demo location (London Heathrow) — a capture off a real panel
shows its owner's sky, and a sky with a clock and distances on it is enough to find the receiver.
Twenty aircraft in a busy sky; the pinned target is a Boeing 787-9 inbound on
<b>Perth → London</b>, so the right-hand card carries its route, airframe and a live instrument
grid, with the operator's ICAO code in its brand colour standing in for a logo. The sparkline in
the left card is a full hour of aircraft-in-range, one bar per minute. Coasting callsigns are greyed
and prefixed <code>~</code>: those positions are dead-reckoned from the last known heading rather
than reported, and the panel says so instead of drawing them like the rest. The row above the
sparkline reads <code>3&nbsp;COASTING</code> rather than <code>LAST HOUR</code> — the two share the
slot, and the count wins whenever there is one. The disc is ringed by a bearing scale graduated
every 10°. The ground is the harness's synthetic stand-in for the map. On the panel it is real
cartography: Esri World Dark Gray Base, see <a href="#data-sources">Data sources</a>.</sub>

**[Quick start](#quick-start) · [Screens](#screens) · [Hardware](#hardware) · [Install](#install) · [Web console](#the-web-console) · [Data sources](#data-sources) · [Troubleshooting](#troubleshooting) · [How it works](#how-it-works)**

</div>

---

## Quick start

1. **Get the board:** a Waveshare ESP32-S3-Touch-LCD-7 ([details and where to buy](#hardware)).
2. **Install:** open the [web flasher](https://mrronco.github.io/AirRadar/flasher/) in
   desktop Chrome or Edge, plug in USB-C and press **Install**. It is for a first install
   only, because it erases the settings.
3. **Set it up on the panel:** Wi-Fi, then your location, then, optionally, a Web & API
   password and your feeder's `aircraft.json` URL ([First boot](#first-boot)). No feeder?
   It shows the sky from adsb.lol instead.
4. **Set a Web & API password** (Settings › Network) before you use the console at
   `http://airradar.local/` for updates or network changes. The console is plain HTTP,
   so use it only on a network you trust ([why](#access-and-the-web--api-password)). Later updates are the
   signed `airradar-ota.bin` from [Releases](https://github.com/MrRonco/AirRadar/releases),
   installed over the network ([Updating](#updating-an-installed-device)).

---

## What it does

AirRadar turns a Waveshare 7-inch ESP32-S3 touch panel into a standalone radar scope.
It polls **your own ADS-B receiver** every two seconds, dead-reckons every target between
polls so the picture stays smooth, and enriches what it sees from a handful of keyless
public APIs — airline, route, airframe, weather.

It is a finished appliance, not a demo sketch. Provisioning, network config, OTA
updates, a web console, Home Assistant integration and a persistent map cache all live
on the device. The only things you supply are Wi-Fi, coordinates and a Web & API password.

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
| **Locked down by default** | Nothing that changes what the device runs or where it connects works from the network until you set a password on the panel, and until then the console serves no position. The console is plain HTTP, so the password guards it from other devices on a network you trust, not from someone watching that network ([details](docs/WEB_CONSOLE.md#access-and-the-web--api-password)). Firmware updates must be signed, so even a stolen password cannot install anything else, and they roll back on their own if the new version fails to start. Feed, route, tile and logo data is validated before it is used. |
| **Runs headless too** | JSON API, Prometheus metrics, live screenshot endpoint, MQTT with Home Assistant auto-discovery, and signed OTA firmware updates over the network. |

---

## Screens

<div align="center">

<img src="docs/img/map-fullbleed.png" width="700" alt="The full-bleed base-map layer on its own: a dark blue ground, bright inside the receiver radius and dimmed outside it, with the bearing bezel's tick marks engraved around the disc edge">

<sub><b>The coverage lens.</b> The map covers all 800×480, but everything outside your receiver's
range is dimmed with a feathered falloff — so the scope still reads as a disc without drawing a
hard edge across the geography. The tiles are Esri World Dark Gray Base, a base with no labels
(see <a href="#data-sources">Data sources</a>): place names at this zoom are not legible across a
room, only textural, and the scope wants a ground rather than a map.
This is the layer alone, with the bearing bezel already engraved into it; the scope chrome is
composited over it. Rendered in the desktop harness, so the ground here is its synthetic stand-in,
calibrated to the real tiles' brightness rather than their geography.</sub>

</div>

<div align="center">

<img src="docs/img/panel-emergency.png" width="700" alt="The same display with an emergency: Air Canada 337 squawking 7600 drawn as a red glyph, an alert strip in the Overview card reading 7600 RADIO, and a red squawk value in the Selected card, while every other target keeps its altitude colour">

<sub><b>The same display, something wrong.</b> A squawk of <b>7600</b> is radio failure, and it is
the one condition that overrides the altitude palette: red glyph, red squawk value, and an alert
strip in the Overview card. The strip says <code>7600 RADIO</code> — the number alone asks the
reader to remember which of three codes it is, and the one moment to not require that is this one.
Every other target keeps its altitude colour, because red means emergency and nothing else, which is also why
the airline brand tile is the only other red on the panel and why it is kept small. Note that the
sparkline is gone: it shares this slot and yields it whenever something is wrong. Rendered in the
desktop harness — waiting for a real 7600 is not a documentation strategy, and the alternative is
flashing a build with the state hardcoded, which is how this device once got boot-looped.</sub>

</div>

**Tap any target** to pin it. The right-hand card fills in with the operator tile,
route, airframe, and a live instrument grid — altitude or flight level, speed, heading,
vertical rate, distance and squawk — plus a seconds-since-last-report counter, so you
always know how fresh the picture is.

**Tap `?`** for the legend. It is deliberately *not* a manual: it explains only what the
display **encodes** — what the colours, sizes, dimming, rings and dots mean — because
anything the panel already labels needs no explanation.

<div align="center">

<img src="docs/img/legend.png" width="700" alt="The legend overlay: three columns headed Targets, Scope and Panels, each entry pairing a live sample — a recoloured aircraft glyph, a ring, a coloured dot, a piece of sample text — with a one-line explanation of what it encodes">

<sub><b>The legend.</b> Every entry carries a live sample drawn by the same code that draws the
real thing, so it cannot drift from the display it explains. Built once at boot and hidden, so
it costs nothing until you ask for it. It documents the marks that carry meaning and nothing
else — including the ones that say the panel is unsure: a <code>~</code> before a coasting
callsign, <code>--</code> for a route it could not resolve, and an amber count meaning more
aircraft are up than the ring is showing.</sub>

</div>

**Everything is configurable on-device.** First boot walks you through Wi-Fi and your
location, on a three-layer touch keyboard and a numpad, then offers a password and a feeder
URL. After that nothing needs a computer — the whole settings tree lives behind the gear.

<div align="center">

<img src="docs/img/panel-settings.png" width="700" alt="The on-device settings screen on its Network tab: four tabs, Radar, Display, Network and System, on the title line, Network underlined; the Network card with Wi-Fi, IP mode, feeder and Home Assistant on the left; the Web access card with the web password and the device's address on the right">

<sub>Settings on the panel, on its Network tab. Four tabs, two cards each, nothing to scroll:
<b>Radar</b> has location, favourites and range, then the class, altitude and watchlist filters;
<b>Display</b> has labels, night mode, metric/imperial units and a time zone picked from a list
rather than typed as a POSIX string, then the map layers; <b>Network</b> has Wi-Fi, static IP,
feeder URL and Home Assistant, then <b>Web access</b>: the <b>Web password</b> row (the Web &amp; API password) beside
the address you type it at; <b>System</b> has reboot, then the version, name and source. Rows are
44 px so a fingertip is the unit of design, not a cursor. The password was called a panel password
for four versions and never locked the panel, which is the sort of thing only a stranger reading
the label notices. Settings reopens on the tab you last used, until the next reboot. Captured
from the desktop harness, which has no real network settings to redact.</sub>

</div>

---

## The web console

Open `http://airradar.local/` from anything on the network. It is laid out for a
desktop on a 1240 px grid and reflows down to a phone, which matters mostly because
the one time you need the console urgently is the one time you are not at your desk.

<div align="center">

<img src="docs/img/web-console.png" width="880" alt="The AirRadar web console: a status strip of five live tiles above an open diagnostics group, a traffic table with a squawk column scrolling inside a box the same height as the panel mirror beside it, and configuration forms for radar, network and integrations">

<sub>The console's own HTML, built from the firmware source and served locally with synthetic
traffic at the demo location; the panel mirror shows the harness render above. The two headline tiles are <b>IN RANGE</b> and <b>COASTING</b>, which measure the same
population; heap and TLS counters moved into <b>DIAGNOSTICS</b>, open here. Clicking a row in the
traffic table pins that aircraft on the panel. The traffic list is the one element on the page
whose length is set by the sky rather than by the design, so it is bounded by the height of the
card beside it and scrolls inside that, with its header pinned. Every value on it is a placeholder:
the demo coordinates, documentation-range addresses and an example SSID.</sub>

</div>

The status strip and traffic table poll `/metrics` and `/api/state` live, and both
**stop polling when the tab is hidden** — this is a microcontroller, and a forgotten
background tab is a real load. The panel mirror is manual-only for the same reason: it
is a 1.1 MB BMP and it blocks the display for about two seconds.

### Access and the Web & API password

Everything sits behind HTTP Basic auth (`admin` + your **Web & API password**) once a
password is set. In short:

- **A new device has no password, and until one is set the console refuses every change
  to what the device runs or where it connects:** firmware updates and Wi-Fi, network,
  MQTT, feeder-URL and password changes are refused, and the panel shows
  **WEB CONSOLE OPEN · SETTINGS › NETWORK** above the scope.
- **The first password can only be set on the touchscreen** (Settings → NETWORK → Web
  password), 8–64 printable ASCII characters, so whoever reaches the console first
  cannot lock you out.
- **Without a password, it serves no position:** no home coordinates, no traffic list,
  no `/screen.bmp`. Counts, the weather, the time zone, the Wi-Fi network name, the
  address settings, the feeder URL and diagnostics stay visible, and the reference says
  how much even those could narrow down where the panel is.
- **It is plain HTTP, with no TLS.** The password crosses your network readable by
  anyone watching it, so use the console only on a network you trust and do not reuse
  the password. Even with it, `/update` installs only signed images.
- **Failed logins back off:** a sixth wrong password from one address starts a lockout
  (**429**) of 30 s, doubling up to 15 min, and settings changes without a password are
  spaced out.
- **Requests are checked before the password is:** the `Host` header must be one of
  the device's own names, requests from other sites are refused, and size, time and
  content type are capped, so a slow or hostile client cannot hold up the display.

The full model, with the guards in order, every refused field, the rate limits, the
request bounds and the response headers, is in
**[docs/WEB_CONSOLE.md](docs/WEB_CONSOLE.md#access-and-the-web--api-password)**.

### API

| Endpoint | Purpose |
|---|---|
| `GET /api/state` | Device state and counts as JSON, plus the full track list (`flights`, `nearest`, `selected`) once a password is set |
| `GET` / `POST /api/config` | Read or write every setting. Booleans must be `1`/`0`/`true`/`false`/`on`/`off`; anything else is a 400. Secrets are never served: `mqtturi` and `feed` come back without their `user:pass`, and posting that redacted value back keeps the stored credentials |
| `GET /metrics` | Prometheus format, including `heap_free` / `heap_min` / `heap_largest` and the [series listed in the reference](docs/WEB_CONSOLE.md#metrics) |
| `GET /screen.bmp` | The live 800×480 framebuffer as a BMP. Needs a password: it shows the map around home |
| `POST /api/select` | Pin an aircraft on the panel by ICAO hex. Needs a password, like the track list |
| `POST /api/probe` | Device-side fetch test — settles "is it my firewall or your firmware?" POST only; a GET answers 405 |
| `GET /api/stalls` | Per-stage loop timing; with a password, also the recent events with their flushed pixels and bounding box |
| `GET /api/heapwalk` | Live heap blocks *with their contents*. **Bench builds only**: compiled in only when `AR_DIAG` is defined, never in a release |
| `POST /update` | Signed OTA firmware upload (see [Updating](#updating-an-installed-device)) |

The last three are diagnostics rather than API surface, and they are in this table
because each one closed an investigation that inspection had failed to close. On this
board CDC-on-boot makes serial awkward, so the device reports on itself over HTTP.
`/api/heapwalk` is the exception: heap contents can include anything the device holds,
passwords included, so release builds leave it out.

Every `/metrics` series added in v7.3.0, for the map, the cache, the feed, the cloud,
DNS, Wi-Fi, the heap trap and the network tasks, is listed with what it reads in
**[docs/WEB_CONSOLE.md](docs/WEB_CONSOLE.md#metrics)**. Each one that says *why*
uses fixed firmware tokens, never upstream text.

`curl -u admin` asks for the password at a prompt, so it never sits in your shell
history:

```bash
curl -s -u admin http://airradar.local/api/state | jq '.flights[0]'
curl -u admin --data-urlencode url=http://<your-pi>:8080/data/aircraft.json \
     http://airradar.local/api/probe
curl -u admin -F "update=@airradar-ota.bin" http://airradar.local/update
```

### Home Assistant

Point AirRadar at your MQTT broker as `mqtt://user:pass@host:1883` (`user:pass@` and
the port are optional; 1883 is the default). On the panel that is Settings › Network:
the **Home Assistant** switch turns it on, and a long press on the row edits the URI.
In the console, once a password is set, it is the *Integrations & firmware* section.
It is plain MQTT, with no TLS, so keep the broker on your LAN.

AirRadar then publishes retained discovery configs, so six sensors — aircraft in
range, aircraft heard, feed rate, source, nearest aircraft and nearest distance — plus
an **emergency squawk** binary sensor in the `safety` device class appear in Home
Assistant with no YAML. The console password does not apply to MQTT: the nearest
aircraft and its distance are published either way.

---

## Hardware

One board. Nothing to solder, nothing to wire, no enclosure required to get started.

### The Waveshare ESP32-S3-Touch-LCD-7

> **[Buy the board on Amazon →](https://link.amazon/B03ZNSVCZ)** (Amazon.ca)
>
> **As an Amazon Associate I earn from qualifying purchases.** That link is an affiliate
> link: it costs you nothing extra and helps fund this project.
>
> <sub>Outside Canada, or if you would rather not use an affiliate link, the board is sold
> directly by [Waveshare](https://www.waveshare.com/esp32-s3-touch-lcd-7.htm) and through
> the usual distributors.</sub>

Everything runs on a single **Waveshare ESP32-S3-Touch-LCD-7 (Rev 1.2)** — a 7-inch
capacitive touchscreen with the microcontroller already on the back of the panel. It
arrives as one assembled unit — roughly US$50–70 depending on the seller at the time of
writing. Plug in USB-C and it boots.

| | |
|---|---|
| **MCU** | ESP32-S3-WROOM-1-**N16R8** — dual-core Xtensa LX7 @ 240 MHz, Wi-Fi + BLE |
| **Flash** | 16 MB QIO — split 3 MB app / 9.9 MB FATFS for the on-device caches |
| **PSRAM** | **8 MB OPI** — this is the part that makes the project possible |
| **Display** | 7" IPS, 800×480, **RGB565 parallel** interface |
| **Touch** | GT911 five-point capacitive, over I²C |
| **Also on board** | CH422G I/O expander, CH343P USB-UART, microSD slot, RS485, CAN, battery header, spare I²C/UART headers |
| **Power** | USB-C, roughly 500 mA in normal use |

**Why this board specifically.** The two things that matter are the *parallel* display
interface and the 8 MB of PSRAM, and they go together. An SPI display cannot move
800×480×16 bits fast enough to redraw a live map; the RGB parallel bus can, because the
panel's DMA scans a framebuffer held in PSRAM continuously. That framebuffer is 768 KB,
which is why 8 MB of PSRAM rather than 2 MB is the deciding spec. The 16 MB flash then
leaves nearly 10 MB of FATFS free for the map cache — enough that,
with a map cached, the device draws it about five seconds after power-on, before Wi-Fi
has even associated.

That same DMA is also the project's central engineering constraint: it consumes most of
the available PSRAM bandwidth all the time, so every pixel the CPU writes is competing
with the panel refresh. Nearly every performance rule in this codebase traces back to it.

### Quirks worth knowing before you buy

Honest notes, all learned the hard way:

- **The backlight is on/off only.** There is no PWM dimming on this board, so night mode
  turns the panel off rather than dimming it.
- **There is a UART slide switch** on the board that gates flashing. In the wrong
  position you get *"No serial data received"* and nothing else. It catches everyone once.
- **The GT911 touch address latches at reset** from the INT pin. Left floating it comes
  up at either 0x5D or 0x14, more or less at random per power cycle. The firmware pins it
  deterministically, but a board sample with dead touch needs the alternate one: set
  `TOUCH_I2C_ADDR` to 0x14 in `firmware/AirRadar/src/hal/hal_display.cpp` and flash that
  build over USB (a build of your own is unsigned, so the network update refuses it).
- **On macOS you need the CH343 driver** — `brew install --cask wch-ch34x-usb-serial-driver`,
  which wants Rosetta on Apple Silicon.

> [!IMPORTANT]
> **The PSRAM setting is not optional.** It must be **OPI PSRAM**. Set wrong, the
> framebuffer fails to allocate and you get a black screen or a boot loop. It is the
> first thing to check on any "the screen is dead" report.

### The rest of the bill of materials

| Part | Notes |
|---|---|
| USB-C cable and a 5 V supply | Power and flashing. ~500 mA. |
| An ADS-B receiver on your LAN | *Optional.* Without one it runs entirely on adsb.lol. A Raspberry Pi running [adsb.im](https://adsb.im) with an RTL-SDR dongle is the usual pairing. |
| A stand or frame | *Optional.* The board has mounting holes; it sits fine on a desk stand. |

Full pin map, panel timings, the GT911 reset sequence and the I²C expander details are
in [`docs/HARDWARE.md`](docs/HARDWARE.md).

---

## Install

### One-click (recommended)

Open the **[web flasher](https://mrronco.github.io/AirRadar/flasher/)** in Chrome or Edge, plug in USB-C, hit **Install**. It
writes a merged image — bootloader, partition table and app — so there is nothing else
to configure.

> [!TIP]
> If the flasher reports *"No serial data received"*, flip the **UART slide switch** on
> the board. It has caught everyone at least once.

> [!WARNING]
> The one-click image is a **first-install** image. Running it on a device you have
> already set up erases NVS — every setting, including the Wi-Fi password, which is
> never recoverable because the web UI is designed not to serve it back. To *update* an
> existing device, use OTA instead: see
> [Updating an installed device](#updating-an-installed-device).

### From source

See [`firmware/BUILD.md`](firmware/BUILD.md) for exact steps. The short version, from
the repo root:

```bash
FQBN='esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi,UploadSpeed=921600'
OUT=firmware/AirRadar/build/esp32.esp32.esp32s3

arduino-cli compile --clean --fqbn "$FQBN" --export-binaries firmware/AirRadar &&
  tests/release/dns-clear-locked.sh "$OUT/AirRadar.ino.elf" &&
  arduino-cli upload --fqbn "$FQBN" -p <your-port> --input-dir "$OUT" firmware/AirRadar
```

`<your-port>` is the board's serial port: `/dev/cu.wchusbserial*` on macOS, usually
`/dev/ttyACM0` or `/dev/ttyUSB0` on Linux. It is one command on purpose: nothing is
uploaded unless the build was clean and the linked image passes the DNS-lock check.
**Keep `--clean`.** `firmware/AirRadar/build_opt.h` is not a build dependency, so a
reused build folder can link an image without the DNS fix, and that image can reboot on
a Wi-Fi rejoin ([`BUILD.md` §3](firmware/BUILD.md#3-compile--flash-path-a--arduino-cli)).

Pinned dependencies — **do not casually upgrade these**, each pin is load-bearing:

| Library | Version | Why pinned |
|---|---|---|
| esp32 Arduino core | 3.3.10 | Partition and FQBN option names shift between releases |
| LVGL | 8.3.11 | v9 changed the object and style API wholesale |
| LovyanGFX | 1.2.25 | RGB panel + GT911 driver behaviour is verified against this |
| ArduinoJson | 6.21.6 | Code uses `DynamicJsonDocument`, which v7 removes |
| PubSubClient | 2.8 | — |

`firmware/lv_conf.h` must be copied next to the LVGL library folder. LVGL will not find
it otherwise, and the failure mode is a confusing wall of missing-symbol errors.

### First boot

A new or erased panel walks you through setup, one screen at a time, each marked
*SETUP 1 OF 4* and so on. The close button and the keyboard's own close key (bottom
left) always go **back one step**, never out. The main screen opens only once a Wi-Fi
network is stored (the panel stores one when it connects to it) and a location is
saved. If the power goes after the location step, the next boot goes straight to the
main screen; the password and feeder URL are still in Settings.

1. **Wi-Fi.** Pick your network and type its password on the touch keyboard. A wrong
   password shows *Connection failed* and the network list comes back by itself, so
   you can pick it again. A network that does not broadcast its name, or one the scan
   missed, goes in by name under *OTHER*.
2. **Location.** Your latitude and longitude in decimal degrees, on the numpad (south
   and west are negative). This is the centre of the scope. `0, 0` is refused,
   because that is what an erased panel has; the web console and `/api/config`
   refuse a move to it too.
3. **Web & API password** (optional: *SKIP*). 8–64 characters, for the user
   `admin`. Until one is set, the panel shows a *WEB CONSOLE OPEN* banner and the
   console refuses firmware updates and Wi-Fi, network, MQTT, feeder-URL and
   password changes ([why](#access-and-the-web--api-password)). The first password
   can only be set on the panel: here, or later under Settings → NETWORK. Leaving the
   field blank is the same as *SKIP*; it never changes a password.
4. **Feeder URL** (optional: *SKIP*), for example
   `http://<your-pi>:8080/data/aircraft.json`. A bare host gets `http://`. Skipping
   keeps the current one: on a new panel, the default
   `http://adsb.local:8080/data/aircraft.json`. It can also be
   changed later on the panel (Settings → NETWORK) or, once a password is set, in the
   console at `http://airradar.local/`.
   A feeder behind Basic auth takes `http://user:pass@<your-pi>:8080/...`. The
   panel's editors, the console, the API and the logs never show that `user:pass`.
   Saving the URL as shown keeps it; to change such a URL, type the credentials
   into it again. Only the `user:pass`
   part is hidden: a key in the query string (`?key=...`) is shown as stored.

That is the whole setup. Everything else has a working default.

A panel that is already set up (Wi-Fi and a location) never sees these screens,
including after an update from v7.2.x. One with Wi-Fi but no location starts at the
location step. One whose Wi-Fi was forgotten starts at Wi-Fi, shows the stored
location to confirm, and leaves out the password step if a password already exists.

### Updating an installed device

Updates go over the network, from the web console's **Firmware** section or with curl:

```bash
curl -u admin -F "update=@airradar-ota.bin" http://airradar.local/update
```

**From v7.3.0 on, a device installs only images signed with the project's release
key.** The file to use is **`airradar-ota.bin` from the
[GitHub release](https://github.com/MrRonco/AirRadar/releases)**, which is the signed
image. The plain `.bin` that `arduino-cli` builds is unsigned and is refused, and so is
anything signed with another key or cut short in transit. A refused upload answers
**500** with the reason (for example *image is not signed* or *signature does not match
the release key*), and the device keeps running the version it had: no reboot, nothing
changed. One request carries exactly one file and nothing else: a request with a
second file part, or with a plain form field, is refused as a whole (**400**, nothing
installed). An upload that stalls for 5 s, or takes more than 2 minutes, is refused
with **408** and also changes nothing. Updating also needs a Web & API password; with
none set, `/update` answers 403.

While an upload is being received the panel is paused: the device reads the image
inside its main loop, so the clock and the traffic stop moving for up to 2 minutes.
When the firmware part starts, the panel goes black and draws one card, **UPDATING
FIRMWARE**, so the pause does not look like a hang. The card is drawn once and not
redrawn during the upload, because every flash write takes the memory bus away from
the display (a redraw then would only make the screen shake). The rest of the screen
is black for the same reason: while the bus is taken, the display can show pixels
from the wrong place, and over the dashboard that looked like the whole screen
sliding sideways in copies. Over black, a misplaced pixel is still black. A refused
upload takes the card down again and the panel carries on; a good one leaves it up
until the restart.

A good upload answers *OK, rebooting*, and the panel restarts on the new version. That
version is **on probation** until it has proved it runs: the display has come up, the
main loop has completed a pass, and Wi-Fi has been up for 15 s (or 2 minutes have
passed without Wi-Fi). If it crashes or resets before then, the next boot goes back
to the previous version on its own. One side effect: a reboot you cause inside that
window, such as saving Wi-Fi settings seconds after an update, also counts as a
failure and returns you to the previous version. Upload again and wait a minute
before changing settings. Images flashed over USB are never on probation. **No new
upload is accepted during probation:** `/update` answers **409** (*not confirmed yet,
retry in a minute*) until the running version is confirmed, because the upload would
overwrite the very version a reset inside the window returns to.

**Coming from v7.2.6 or earlier:** older versions accept any image, and they ignore
the signature block on a signed one, so v7.3.0's `airradar-ota.bin` installs on them
the usual way. Every update after that must be signed. That first update is the
unprotected one: until v7.3.0 has confirmed itself, a reset brings back v7.2.6, which
accepts any image. **Keep the panel powered until it has been back on Wi-Fi for about
15 s** (two minutes if it cannot join); if it comes back on v7.2.6, upload v7.3.0
again.

**Building your own firmware:** your build is not signed with the release key, so a
v7.3.0 device refuses it over the network. Flash it over USB instead
([`firmware/BUILD.md`](firmware/BUILD.md)). If you want OTA for your own builds,
`tools/ota-keygen.sh` makes your own key and public-key header, and
`tools/ota-sign.sh` signs with it. A device running that build then accepts only
your key, not the project's releases.

---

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
>
> **A map cached by an earlier version is not shown.** The first Esri fetch for each
> range overwrites it in place. Until then the scope draws on the plain dark ground.
> Nothing is deleted or written at upgrade.

---

## Troubleshooting

| Symptom | What to check |
|---|---|
| Black screen or a boot loop after a build of your own | PSRAM must be **OPI** (`PSRAM=opi` in the FQBN). |
| The flasher says *No serial data received* | Flip the board's **UART slide switch** and try again. |
| Touch does nothing | This board sample latches the GT911 at 0x14: set `TOUCH_I2C_ADDR` in `firmware/AirRadar/src/hal/hal_display.cpp` and flash that build over USB. |
| The Overview status reads `CLOUD · …`, not `LOCAL` or your feeder's name | The panel cannot reach your feeder. Check the feeder URL (Settings › Network › Feeder): on an adsb.im Pi, tar1090 is on port **8080** at `/data/aircraft.json`, and port 80 is its config app. A feeder on another VLAN needs a firewall pass rule to that port. `POST /api/probe` (needs the password) runs the fetch from the device and says which it is. |
| `FEED · <reason>` in amber | The feeder answered, but its body could not be read. `airradar_feed_last_parse_error` in `/metrics` names the reason. |
| The cloud view goes dark after about an hour | adsb.lol is rate-limiting the panel (**HTTP 429**, `airradar_cloud_last_failure{reason="http_status"}`). The panel backs off by itself ([Data sources](#data-sources)); your own feeder avoids it. |
| No map, only a plain dark ground | `airradar_map_status{reason="..."}` in `/metrics` says why ([reference](docs/WEB_CONSOLE.md#metrics)). |
| A *WEB CONSOLE OPEN* banner, and the console refuses changes | Set a Web & API password on the panel: Settings › Network › Web password. |
| `/update` answers 403, 409 or 500 | 403: no password is set yet. 409: the last update is still on probation, so retry in a minute. 500: the image is not the signed `airradar-ota.bin` (a build of your own goes on over USB). |
| `airradar_dns_redirect_missing 1`, or reboots on a Wi-Fi rejoin, after a build of your own | It was built from a stale build folder without the DNS fix. Rebuild with `--clean` ([From source](#from-source)). |
| The caches never mount (`airradar_fs_ok` reads 0) | Erase the cache region only, as [`firmware/BUILD.md`](firmware/BUILD.md) §E.7 says; settings are kept. |

More for the feeder and network side is in [`docs/HARDWARE.md`](docs/HARDWARE.md#network-example-setup--adapt-to-yours).

---

## How it works

<details>
<summary><b>Architecture</b> — threading, rendering, and where the caches live</summary>

<br>

**Threading contract.** `loop()` on core 1 owns everything mutable: all LVGL calls, the
track array, and NVS. Network runs as short-lived tasks on core 0 that write into
pending buffers under a `portMUX`. No network task ever touches a track or an LVGL
object. This one rule is why the display never tears during a fetch.

```
core 1  loop()  ──▶ LVGL render · touch · tracks[] · NVS · MQTT
                     ▲
                     │ pending buffers, guarded by g_dataMux
                     │
core 0  tasks   ──▶ feeder · routes · weather · ISS · map tiles · logos
```

**Rendering is event-driven.** There is no refresh loop. The RGB panel's DMA scans the
PSRAM framebuffer continuously at roughly 25 MB/s, and that is most of the available
bandwidth — so every widget write is change-cached and nothing repaints unless the
value actually changed.

**One FATFS cache**, because the network is the fragile part:

- `/mp/r<km>` — the stitched base map, fetched once and reused indefinitely. It is on
  screen about 5 seconds after boot, *before Wi-Fi finishes associating.* Since v7.3.0
  each file ends in a 24-byte record (a **recipe version**, range, location and a CRC)
  written in the same pass as the pixels. A check covering only the inputs would leave
  every device that already had a map showing the old tint forever after a style
  change, with no error and no way to tell from the panel; with the record, a file that
  does not hold what its name says is ignored and refetched rather than shown. A map
  cached by v7.2.x has no record, and one from an older recipe has the wrong one: either
  is not drawn and not deleted, and the first verified fetch of that range overwrites it
  in place. Nothing is written to flash at boot to get there.

Airline logos (24 slots) and resolved routes (192 callsigns) are cached in **RAM
only**, and fetched again after a reboot, one at a time as aircraft appear. Until
v7.3.0 they were also kept on flash, but every flash write makes the whole screen
shake for up to a third of a second (below), and no schedule made that rare enough.
An older version's `/lg/` and `/rt/tbl` files stay on the partition unused, because
deleting them would be a flash write too. To reclaim the space, erase the cache
region as `firmware/BUILD.md` describes (settings are kept; the map is fetched again).

**Track lifecycle.** Fresh under 20 s draws a solid glyph. From 20–60 s it goes
translucent and *coasts* — position extrapolated from the last known heading and speed.
Past 60 s it drops. Selection is held by ICAO hex, so it survives every refresh and
clears only when the aircraft is genuinely gone.

</details>

<details>
<summary><b>Hard-won lessons</b> — the bugs that shaped this codebase</summary>

<br>

Every non-negotiable rule in [`CLAUDE.md`](CLAUDE.md) is a real debugging session. The
interesting ones:

**The wiggle.** The whole image sheared intermittently. Root cause: `lv_obj_add_flag`
and `clear_flag` invalidate the object *unconditionally* — even when the flag already
held that value. A `setHidden()` call ran every tick on the map image, repainting a
392×392 region four times a second into a PSRAM bus the panel DMA already needed. It
only ever appeared once a base map existed, which is why it looked intermittent. Fix:
change-cache every write, flags included.

**A 96 KB draw buffer that broke the network.** Internal SRAM settled at ~17 KB, which
is permanently below the TLS floor, so routes, weather and new logos were shed forever
and the device eventually rebooted. Worse, below the floor each optional fetch *still*
spawned a 12 KB-stack task just to discover the gate was shut — about 80 no-op
create/destroy cycles a minute, which was itself the fragmentation engine pinning the
largest free block at 10 KB. Halving the buffer and checking the gate in loop context
took free heap from **17 KB to 159 KB** and the largest block from 10 KB to 65 KB.

**`setSwapBytes(true)` silently disabled the fast path.** With the flag on, LovyanGFX
resolves `pushImage` through a pixelcopy specialisation that sets `no_convert = false`
and skips `Panel_FrameBufferBase::writeImage`'s per-row `memcpy` — so every flushed
pixel became an individual convert-and-store into PSRAM. Byte-swapping ourselves in
internal SRAM first keeps the bulk copy.

**The GT911 touch address is a coin flip.** It latches from the INT pin at reset, so
left floating it comes up at 0x5D or 0x14 more or less at random per power cycle. The
CH422G init does a controlled reset — INT driven low while TP_RST pulses — pinning
0x5D every boot.

**Four heap hypotheses that were wrong.** A slow internal-heap drain was blamed on
per-TLS-connection leakage, then TIME_WAIT socket exhaustion, then missing feeder
keep-alive, then the feeder itself. All four were measured, all four were falsified,
and all four are written down in [`docs/V7_PORT.md`](docs/V7_PORT.md) specifically so
nobody retries them.

The fourth is the instructive one. Per-subsystem counters said the feeder owned the
whole drain and the ISS poller contributed *exactly zero* — and that zero was a
variable declared, exported to `/metrics`, and never once incremented. It read like a
measurement for three sessions. The culprit was the ISS poller: `vTaskDelete(NULL)`
never returns, so a `DynamicJsonDocument` declared in a task function never runs its
destructor. 1,088 bytes every 15 seconds is 72.5 B/s against a measured 72.7. It was
found by dumping the surviving heap blocks' *contents*, which read
`iss_position.latitude.51.4031` — no inference required.

</details>

<details>
<summary><b>The v7.1 design pass</b> — what a formal UI audit changed</summary>

<br>

v7.1 acted on a full internal design audit that scored the panel **3.9/10**. The headline finding: the radar was not the hero of its own display.
The SETTINGS button measured **7.26× denser and 14.7× brighter** than the entire scope,
and chrome outweighed the disc 1.26 : 1 by area. It is now 0.82 : 1.

The fixes were measured rather than stylistic:

- Card shadows bought **1.009 : 1** of contrast for a 3.4 KB uncached buffer plus two
  blur passes per card per repaint. Deleted.
- Card opacity at 216 forced `LV_COVER_RES_NOT_COVER`, recompositing the screen root
  beneath every 1 Hz label, for a **1.057 : 1** visual difference. Cards are now opaque.
- Values went 20 → 22 px to clear the 16-arcminute ISO 9241-303 legibility floor, and
  tabular figures were frozen into Inter with `pyftfeatfreeze` so live numbers stop
  shimmying as digits change. (The viewing distance used in that calculation was
  assumed, not measured. It has since been measured at 900 mm, where 22 px is 11.5′ —
  the size change was still right, the arithmetic behind it was not. See v7.2.5.)
- Eight type faces became six.

And one genuine safety bug: `altColorRGB`'s unknown-altitude branch returned a value
byte-identical to the emergency red, so an aircraft reporting no altitude was
indistinguishable from a 7700 squawk. Unknown is now ivory. Red belongs to emergencies
alone.

</details>

---

## Repo layout

```
firmware/AirRadar/       v7 LVGL application — about 25,400 lines of C++ in 189 files
                         (generated assets and the vendored JPEG decoder not counted)
  src/core/                state, track lifecycle, dead reckoning
  src/net/                 feeder, enrichment, map tiles, logos
  src/ui/                  scope, cards, settings, legend, bezel, sparkline, theme
  src/svc/                 web console + API, OTA, MQTT
  src/hal/                 display, touch, backlight
  src/logic/               host-testable decisions: validation, policy, parsers, caches
firmware/tools/          asset and font generation
flasher/                 ESP Web Tools one-click installer (GitHub Pages), vendored
tests/                   host unit tests, browser tests, release checks
tools/                   repo policy check, release build, OTA signing
docs/                    hardware notes, port log, history, roadmap, testing,
                         web console reference (WEB_CONSOLE.md), HIL records
AirRadar.ino             legacy v6 single-sketch app: reference only, never flash it
LICENSES/                upstream licence texts for the bundled components
CLAUDE.md                engineering contract: the rules, threading, conventions
```

`AirRadar.ino` at the root is **v6** — the original single-file immediate-mode app. It
is kept because it is the proven reference for the hardware bring-up and data logic that
v7 was ported from. New work goes in `firmware/AirRadar/`.

> [!CAUTION]
> **Do not flash the root `AirRadar.ino`.** It is documentation, not firmware: its web
> console has no authentication and no Host or Origin check, and saving any Wi-Fi setting
> there erases the stored Wi-Fi password. Install v7 from `firmware/AirRadar/`.

---

## Roadmap

Shipped in v7.1: full-bleed map · spatial label decluttering · FATFS map and route
caches · legend overlay · desktop web console · six-face type scale with tabular figures.
In v7.2.4–v7.2.5, two design audits totalling 69 implemented findings: the bearing
bezel, metric/imperial units, a list-based time zone picker, the approach readout and
the traffic sparkline. v7.3.0 is a security release, the first after an independent
review: a console that refuses dangerous changes until a password exists, signed OTA
with working rollback, validated network input and caches, and published images
rendered on synthetic data. See [`docs/HISTORY.md`](docs/HISTORY.md).

Still open — see [`docs/ROADMAP.md`](docs/ROADMAP.md):

- ETA to *destination* (v7.2.5 shipped time-to-you, which is a different question)
- Session stats beyond the hour — max range today, peak count
- A served `/live` page in the web console
- Trails, aircraft-type silhouettes, dusk dimming

**Solved in v7.2: the internal-heap drain.** Free internal SRAM used to fall
~72 B/s from boot and never recover, eventually starving mbedTLS so weather and
new logo fetches stopped. Cause: `vTaskDelete(NULL)` never returns, so a
`DynamicJsonDocument` declared in a task function never runs its destructor —
`issTask` leaked 1,088 bytes on every 15-second poll. Confirmed over a 21-hour
soak at 0.23 B/s with zero shed fetches.

**Solved in v7.2.1: the intermittent whole-screen shake.** Every FATFS write
starves the panel DMA — flash and PSRAM share the MSPI bus, and
`CONFIG_SPI_FLASH_AUTO_SUSPEND` is disabled in the prebuilt libraries, so a
write cannot be suspended. A 2,592-byte logo cost 222 ms of blocked bus. Cost is
fixed overhead rather than bytes, so chunking makes small writes *worse*;
frequency is the only lever. Logo and route saves were spread out — measured
over 7.6 hours, from roughly one shake a minute to one an hour — and v7.3.0 removes
them: logos and routes are RAM only, so the map cache, written after a range or
location change, is the one recurring flash write left. Saving a setting (NVS) and
installing an update still write flash, once each.

**Corrected in v7.2.5: a viewing distance nobody had measured.** Two design reviews
and six source comments reasoned from "read from 1–3 metres, ambient" — a figure this
README's own author invented and then cited as established. It is a desk display read
from 0.9 m. The largest finding of the second audit, that most of the panel's text
falls below the acuity limit, was an artefact of the invented number and was withdrawn.
`CLAUDE.md` now carries the measured angular size of all six faces, and the useful
inversion is that at desk distance the panel has headroom for *more* information.

**Solved in v7.2: an oversized repaint.** `lv_obj_move_foreground()` invalidates
its entire parent, and it was called twice per new aircraft to raise a marker
that is hidden almost always — repainting the whole scope disc. Worst repaint
53% of the screen → 11%. Write-ups in [`docs/V7_PORT.md`](docs/V7_PORT.md) notes
12–14.

---

## Built with Claude

This project was developed with **[Claude Code](https://claude.com/claude-code)**
(Anthropic) doing most of the implementation, and there is no point pretending
otherwise — so here is what that actually looked like.

The work was done against real hardware in a tight loop: flash the board, pull the panel
over `GET /screen.bmp`, read `GET /metrics`, compare against what was expected, fix,
repeat. That feedback loop is the reason the diagnostic endpoints exist at all — they
were built so the firmware could be debugged by something that cannot physically look at
the screen, and they turned out to be genuinely useful on their own.

It was not magic, and the repo is honest about that. Four hypotheses for the
internal-heap drain were confidently wrong — per-connection TLS leakage, then TIME_WAIT
socket exhaustion, then missing feeder keep-alive, then the feeder itself. Each was
measured and falsified. All four are written down in
[`docs/V7_PORT.md`](docs/V7_PORT.md) precisely so the next person does not spend a
session rediscovering them. The real cause, found in v7.2, is in *Hard-won lessons*
above.

[`CLAUDE.md`](CLAUDE.md) is the working context file for that collaboration, and it is
worth reading even if you never touch an LLM. It deliberately does not repeat this
README — it is the accumulated hardware truth of this board. Every one of its
non-negotiable rules cost a real debugging session or a review finding, and if you are
porting to similar hardware it is the more useful document of the two.

Design direction, hardware decisions, priorities and the final call on every change
were the author's.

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

Third-party components keep their own terms — see
**[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)** and [`LICENSES/`](LICENSES/). Two
worth knowing about:

- The generated `font_*.c` glyph data stays under the **SIL Open Font License 1.1**, not
  the GPL — OFL requires the font software be distributed entirely under the OFL.
- The pre-built images in `flasher/` statically link LGPL-2.1 arduino-esp32 and
  Apache-2.0 Espressif components. All are GPL-3-compatible; note that Apache-2.0 is
  compatible with GPL **v3 only**, which is why this is v3-or-later and not v2.

Map imagery the firmware draws is Esri World Dark Gray Base: Esri, HERE, Garmin, ©
[OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, and the GIS user
community. The web console footer and the panel's About card show that whole credit, the
scope shows "Esri · (c) OpenStreetMap", and the credit travels with any redistribution. The images in
`docs/img/` use the desktop harness's synthetic ground, not Esri tiles.
