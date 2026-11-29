# How AirRadar works

The architecture, the bugs that shaped it and where things live in the
repository. The rules a change has to keep are in [`CLAUDE.md`](../CLAUDE.md),
and the port's own findings are in [`V7_PORT.md`](V7_PORT.md).

## Architecture

Threading, rendering, and where the caches live.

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
shake for up to a third of a second
([`HISTORY.md`, v7.2.1](HISTORY.md#v721--the-shake)), and no schedule made that rare enough.
An older version's `/lg/` and `/rt/tbl` files stay on the partition unused, because
deleting them would be a flash write too. To reclaim the space, erase the cache
region as [`firmware/BUILD.md`](../firmware/BUILD.md) describes (settings are kept; the map is fetched again).

**The cloud fallback.** The fallback runs only when your feeder cannot be reached or
answers with an error. It asks adsb.lol every 8 s, and adsb.lol allows 500 requests a
day per IP address without a key, so about 67 minutes of continuous fallback use up the
day's allowance (the README's [Data sources](../README.md#data-sources)). If adsb.lol
itself is failing, the panel waits 8 s before trying again, then doubles the wait up to
5 minutes: about 17 attempts in the first hour of an outage, and at most 12 an hour
after that. (Until v7.3.0 the fallback was airplanes.live, which now refuses keyless
requests.) Your own feeder is polled at 2 s because it is yours.

**Track lifecycle.** Fresh under 20 s draws a solid glyph. From 20–60 s it goes
translucent and *coasts* — position extrapolated from the last known heading and speed.
Past 60 s it drops. Selection is held by ICAO hex, so it survives every refresh and
clears only when the aircraft is genuinely gone.

## Hard-won lessons

The bugs that shaped this codebase.

Every non-negotiable rule in [`CLAUDE.md`](../CLAUDE.md) is a real debugging session. The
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
and all four are written down in [`V7_PORT.md`](V7_PORT.md) specifically so
nobody retries them.

The fourth is the instructive one. Per-subsystem counters said the feeder owned the
whole drain and the ISS poller contributed *exactly zero* — and that zero was a
variable declared, exported to `/metrics`, and never once incremented. It read like a
measurement for three sessions. The culprit was the ISS poller: `vTaskDelete(NULL)`
never returns, so a `DynamicJsonDocument` declared in a task function never runs its
destructor. 1,088 bytes every 15 seconds is 72.5 B/s against a measured 72.7. It was
found by dumping the surviving heap blocks' *contents*, which read
`iss_position.latitude.51.4031` — no inference required.

## The v7.1 design pass

What a formal UI audit changed.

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
desktop/                 UI harness: every screen on a Mac, no board needed
tests/                   host unit tests, browser tests, release checks
tools/                   repo policy check, release build, OTA signing
docs/                    the documents, indexed in docs/README.md: install, screens,
                         web console, hardware, this file, port log, history,
                         roadmap, testing, HIL records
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
