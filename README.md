<div align="center">

# AirRadar

**A real-time ADS-B air-traffic radar that runs entirely on an ESP32-S3 touchscreen.**

No cloud account. No API key. No companion app. Point it at your own receiver and it
draws the sky above your house on a 7-inch panel.

[![firmware](https://img.shields.io/badge/firmware-v7.2.6-6fc7d8?style=flat-square)](docs/HISTORY.md) [![platform](https://img.shields.io/badge/ESP32--S3-16MB%20%2F%208MB%20PSRAM-9b8ce0?style=flat-square)](docs/HARDWARE.md) [![ui](https://img.shields.io/badge/LVGL-8.3.11-ffc061?style=flat-square)](https://lvgl.io) [![data](https://img.shields.io/badge/API%20keys%20required-none-6fc7d8?style=flat-square)](#data-sources) [![install](https://img.shields.io/badge/install-one--click%20web%20flasher-9b8ce0?style=flat-square)](https://mrronco.github.io/AirRadar/flasher/) [![license](https://img.shields.io/badge/license-GPL--3.0--or--later-ffc061?style=flat-square)](LICENSE) [![coffee](https://img.shields.io/badge/buy%20me%20a%20coffee-mrronco-9b8ce0?style=flat-square&logo=buymeacoffee&logoColor=white)](https://www.buymeacoffee.com/mrronco)

<img src="docs/img/panel.png" width="820" alt="AirRadar main screen: a dark base map under a coverage disc ringed by a graduated bearing bezel, twenty aircraft around London Heathrow with their callsigns, low arrivals in amber clustered near the centre, a coasting callsign prefixed with a tilde, a full hour of traffic history as a sparkline in the left card, and a Qantas 787-9 pinned in the right-hand card with its Perth to London route and a live instrument grid">

<sub>Rendered by the firmware's own UI code in the <a href="desktop/README.md">desktop harness</a>,
on synthetic traffic around a public demo location (London Heathrow) — a capture off a real panel
shows its owner's sky, and a sky with a clock and distances on it is enough to find the receiver.
Twenty aircraft on a busy afternoon; the pinned target is a Boeing 787-9 inbound on
<b>Perth → London</b>, so the right-hand card carries its route, airframe and a live instrument
grid, with the operator's ICAO code in its brand colour standing in for a logo. The sparkline in
the left card is a full hour of aircraft-in-range, one bar per minute. Coasting callsigns are greyed
and prefixed <code>~</code>: those positions are dead-reckoned from the last known heading rather
than reported, and the panel says so instead of drawing them like the rest. The row above the
sparkline reads <code>3&nbsp;COASTING</code> rather than <code>LAST HOUR</code> — the two share the
slot, and the count wins whenever there is one. The disc is ringed by a bearing scale graduated
every 10°. The ground is the harness's synthetic stand-in for the map; on the panel it is real
cartography.</sub>

</div>

---

## What it does

AirRadar turns a Waveshare 7-inch ESP32-S3 touch panel into a standalone radar scope.
It polls **your own ADS-B receiver** twice a second, dead-reckons every target between
polls so the picture stays smooth, and enriches what it sees from a handful of keyless
public APIs — airline, route, airframe, weather.

It is a finished appliance, not a demo sketch. Provisioning, network config, OTA
updates, a web console, Home Assistant integration and persistent caches all live on
the device. The only things you supply are Wi-Fi and coordinates.

| | |
|---|---|
| **Feeder-first** | Reads `aircraft.json` from any readsb/tar1090 feeder (adsb.im, PiAware, dump1090-fa) at 2 s. Falls back to airplanes.live automatically and snaps back on its own. |
| **It never stops moving** | Targets are dead-reckoned from heading and ground speed between polls. Lose a report and the glyph goes translucent and *coasts* along its last vector before dropping at 60 s. |
| **Reads at a glance** | Glyph colour encodes altitude band, glyph size encodes proximity, a white ring marks selection, a square marks military, gold marks your watchlist. **Red is reserved for emergency squawks** — 7500, 7600, 7700 — and nothing else uses it. |
| **Real base map** | CARTO dark tiles stitched on-device into one 800×480 image behind the whole screen, dimmed outside your coverage radius so the disc still reads as the instrument. |
| **Knows the flight** | Airline logo and name, origin → destination, airframe type, registration and year — resolved lazily and cached to flash so they survive a reboot. |
| **Says what is coming toward you** | `NEAREST` is not just a distance. Closing traffic reads `9 KM IN 3 MIN`; anything on its way out reads `OUTBOUND`. Computed from data already on the wire — no network, no extra fetch. |
| **Remembers the last hour** | A sparkline of aircraft-in-range per minute, so "is this busy or quiet?" has an answer. 60 bytes of RAM, repainted once a minute, nothing written to flash. |
| **Says when it does not know** | Coasted positions are marked, a departed pin stops reporting `LIVE`, an unsynced clock says `SYNCING` rather than a plausible time, and a capped track list says `OF 57`. |
| **Runs headless too** | JSON API, Prometheus metrics, live screenshot endpoint, MQTT with Home Assistant auto-discovery, and OTA firmware upload over the network. |

---

## Screens

<div align="center">

<img src="docs/img/map-fullbleed.png" width="700" alt="The full-bleed base-map layer on its own: a dark blue ground, bright inside the receiver radius and dimmed outside it, with the bearing bezel's tick marks engraved around the disc edge">

<sub><b>The coverage lens.</b> The map covers all 800×480, but everything outside your receiver's
range is dimmed with a feathered falloff — so the scope still reads as a disc without drawing a
hard edge across the geography. The tiles are CARTO <code>dark_nolabels</code>: place names at this
zoom are not legible across a room, only textural, and the scope wants a ground rather than a map.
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

**Everything is configurable on-device.** First boot scans for Wi-Fi and gives you a
three-layer touch keyboard; coordinates go in on a numpad. After that nothing needs a
computer — the whole settings tree lives behind the gear.

<div align="center">

<img src="docs/img/panel-settings.png" width="700" alt="The on-device settings screen scrolled to the Display group: target labels, night mode, weather strip, units, 12/24-hour clock and time zone on the left; Wi-Fi, IP mode, feeder and Home Assistant on the right; a pinned footer below both">

<sub>Settings on the panel, scrolled to the Display group. Location, favourites and range;
metric/imperial units and a time zone picked from a list rather than typed as a POSIX string;
class, altitude and watchlist filters; Wi-Fi, static IP, feeder URL and Home Assistant. Rows are
44 px so a fingertip is the unit of design, not a cursor. The credential under SYSTEM is the
<b>Web &amp; API password</b> — it was called a panel password for four versions and never locked
the panel, which is the sort of thing only a stranger reading the label notices. The footer stays
pinned while the columns scroll. Captured from the desktop harness, which has no real network
settings to redact.</sub>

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

### API

Everything sits behind HTTP Basic auth (`admin` + your **Web & API password**) once a
password is set. Writes are additionally guarded by validating the `Host` header
against the names this device answers to, *then* matching `Origin` against it — an
origin check alone proves only that a requester agrees with itself, which under DNS
rebinding it always does.

| Endpoint | Purpose |
|---|---|
| `GET /api/state` | Full track list + device state as JSON |
| `GET` / `POST /api/config` | Read or write every setting |
| `GET /metrics` | Prometheus format, including `heap_free` / `heap_min` / `heap_largest` |
| `GET /screen.bmp` | The live 800×480 framebuffer as a BMP |
| `POST /api/select` | Pin an aircraft on the panel by ICAO hex |
| `GET /api/probe?url=` | Device-side fetch test — settles "is it my firewall or your firmware?" |
| `GET /api/stalls` | Per-stage loop timing, flushed pixels and their bounding box |
| `GET /api/heapwalk` | Live heap blocks *with their contents* — how the 72 B/s leak was caught |
| `POST /update` | OTA firmware upload |

The last three are diagnostics rather than API surface, and they are in this table
because each one closed an investigation that inspection had failed to close. On this
board CDC-on-boot makes serial awkward, so the device reports on itself over HTTP.

```bash
curl -s http://airradar.local/api/state | jq '.tracks[0]'
curl -F "update=@firmware/airradar-ota.bin" http://airradar.local/update
```

### Home Assistant

Enable MQTT in Integrations and AirRadar publishes retained discovery configs, so six
sensors — aircraft in range, aircraft heard, feed rate, source, nearest aircraft and
nearest distance — plus an **emergency squawk** binary sensor in the `safety` device
class appear in Home Assistant with no YAML.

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
leaves nearly 10 MB of FATFS free for the map, logo and route caches — enough that the
device draws a full base map about five seconds after power-on, before Wi-Fi has even
associated.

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
  deterministically, but a board sample with dead touch just needs the alternate address.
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
| An ADS-B receiver on your LAN | *Optional.* Without one it runs entirely on airplanes.live. A Raspberry Pi running [adsb.im](https://adsb.im) with an RTL-SDR dongle is the usual pairing. |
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
> existing device, use OTA instead: the web console's **Firmware** section, or
> `curl -F "update=@airradar-ota.bin" http://airradar.local/update`.

### From source

See [`firmware/BUILD.md`](firmware/BUILD.md) for exact steps. The short version:

```bash
FQBN='esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashMode=qio,FlashSize=16M,\
PartitionScheme=app3M_fat9M_16MB,PSRAM=opi,UploadSpeed=921600'

arduino-cli compile --fqbn "$FQBN" firmware/AirRadar
arduino-cli upload  --fqbn "$FQBN" -p /dev/cu.wchusbserial* firmware/AirRadar
```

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

1. The panel scans for Wi-Fi. Pick your network, type the password on the touch keyboard.
2. Enter your latitude and longitude on the numpad. This is the centre of the scope.
3. Open `http://airradar.local/` and set your **Feeder URL**
   (`http://<your-pi>:8080/data/aircraft.json`).

That is the whole setup. Everything else has a working default.

---

## Data sources

Every source is keyless and free. Nothing about you is sent anywhere — the aircraft
data path is your antenna to your panel.

| Source | Used for | Cadence |
|---|---|---|
| Your feeder (readsb/tar1090) | Aircraft — **primary** | 2 s |
| [airplanes.live](https://airplanes.live) | Aircraft — automatic fallback | 8 s |
| [adsbdb](https://www.adsbdb.com) | Airline name, origin → destination | Lazy, cached to flash |
| [Open-Meteo](https://open-meteo.com) | Local conditions and wind | ~15 min |
| [CARTO](https://carto.com/basemaps) | Dark base map tiles | Once per {lat, lon, range} |
| [esp32flight-logos](https://github.com/theqkash/esp32flight-logos) | Airline logos — *optional layer, no licence granted* | On demand, cached to flash |
| open-notify | ISS overhead | 15 s |

The 8 s fallback interval is **API courtesy** — airplanes.live is free and unmetered, so
please do not tighten it. Your own feeder is polled at 2 s because it is yours.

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

**Three FATFS caches**, because the network is the fragile part:

- `/mp/r<km>` — the stitched base map, fetched once and reused indefinitely. It is on
  screen about 5 seconds after boot, *before Wi-Fi finishes associating.* Its key
  carries a **recipe version** alongside `{lat, lon}`: a cache key covering only the
  inputs would leave every device that already had a map showing the old tint forever
  after a style change, with no error and no way to tell from the panel.
- `/lg/<ICAO>` — airline logos, with a 24-slot RAM tier in front.
- `/rt/tbl` — resolved routes. A callsign's route is static, so caching it means origin
  and destination survive both a reboot and a network outage.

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
firmware/AirRadar/       v7 LVGL application — ~10,600 lines of C++ across 42 files
  src/core/                state, track lifecycle, dead reckoning
  src/net/                 feeder, enrichment, map tiles, logos
  src/ui/                  scope, cards, settings, legend, bezel, sparkline, theme
  src/svc/                 web console + API, MQTT
  src/hal/                 display, touch, backlight
firmware/tools/          asset and font generation
flasher/                 ESP Web Tools one-click installer (GitHub Pages)
docs/                    hardware notes, port log, history, roadmap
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
the traffic sparkline.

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
frequency is the only lever. Logo and route saves are now spread out — measured
over 7.6 hours, from roughly one shake a minute to one an hour.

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

It was not magic, and the repo is honest about that. Three separate hypotheses for the
internal-heap drain were confidently wrong — per-connection TLS leakage, then TIME_WAIT
socket exhaustion, then missing feeder keep-alive. Each was implemented, measured,
falsified and reverted. All three are written down in
[`docs/V7_PORT.md`](docs/V7_PORT.md) precisely so the next person does not spend a
session rediscovering them. The bug is still open.

[`CLAUDE.md`](CLAUDE.md) is the working context file for that collaboration, and it is
worth reading even if you never touch an LLM. It deliberately does not repeat this
README — it is the accumulated hardware truth of this board. Every one of its eighteen
non-negotiable rules cost a real debugging session, and if you are porting to similar
hardware it is the more useful document of the two.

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

Aircraft data from your own receiver and [airplanes.live](https://airplanes.live).
Routes from [adsbdb](https://www.adsbdb.com). Weather from
[Open-Meteo](https://open-meteo.com). Base map © [CARTO](https://carto.com/basemaps),
map data © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors.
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

Map imagery committed here is © [CARTO](https://carto.com/attributions), data ©
[OpenStreetMap](https://www.openstreetmap.org/copyright) contributors. That attribution
travels with any redistribution.
