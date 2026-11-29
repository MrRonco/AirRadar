<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# The UI harness

Runs AirRadar's screens in a window on a Mac, so a layout change can be looked
at in seconds instead of three minutes, and so rare states can be *chosen*
rather than waited for.

It is a development tool. It is **not** part of the firmware, nothing in
`firmware/` knows it exists, and the panel never needs a computer — it boots,
joins Wi-Fi and runs standalone exactly as before.

```
make          # build
./airradar-ui # a window opens
```

Only dependency is SDL2 (`brew install sdl2`). LVGL is reused from the Arduino
library folder you already build the firmware with, so there is no second copy
to keep in sync. Override with `make LVGL=/path/to/lvgl` if yours lives
elsewhere.

## Why

On the device, looking at anything costs a compile, an OTA flash, a reboot and
a `GET /screen.bmp` — call it three minutes, and it needs the panel physically
present and free. Worse, seeing a state that is not currently happening
(an emergency squawk, −40 °C, the settings screen) meant flashing firmware with
the state hardcoded. One of those probe builds put `uiShow(SCR_SETTINGS)` in
`uiInit()` ahead of `settingsBuild()`, dereferenced a screen of null widget
pointers, and boot-looped the device — it died before `webBegin()`, so there was
no OTA route back and it had to be recovered over USB.

Here a scenario is a keypress and nothing can be bricked.

## Keys

| | |
|---|---|
| `1`–`9` | pick a scenario |
| `space` | next scenario (the only way to reach 10) |
| `m` / `g` / `/` | main · settings · legend |
| `s` | write `shot.bmp` |
| `q` | quit |

Mouse is touch. Clicking the range chevrons, the gear and the `?` all work.

## Headless

```
./airradar-ui --shot out.bmp                       # main screen
./airradar-ui --shot out.bmp --screen settings     # or legend, or tz
./airradar-ui --shot out.bmp --scenario 3
./airradar-ui --shot out.bmp --imperial            # the other unit system
./airradar-ui --shot out.bmp --screen settings --tab network   # or radar, display, system
./airradar-ui --shot out.bmp --screen map          # the base-map layer alone
./airradar-ui --shot out.bmp --screen update       # OTA notice; runs --check otanotice first
./airradar-ui --shot out.bmp --screen credit --scenario 8   # map credit; checks its one-line box
./airradar-ui --shot out.bmp --map ground.rgb565   # a real ground instead
./airradar-ui --shot out.bmp --open-console        # no Web & API password
./airradar-ui --shot out.bmp --firstrun location   # a first-run step (below)
./airradar-ui --check wifi                         # a behaviour check (below)
make shots                                         # every scenario, plus every check -> shots/
make checks                                        # the checks alone
```

`--check NAME` drives the real screens through a sequence, pressing the same
buttons and sending the same keyboard events a finger does, and exits
non-zero on any failed expectation:

| check | sequence |
|---|---|
| `wifi` | wrong password, connect timeout, three RESCANs, right password (CLAUDE.md rule 39); then, from settings, closing during a connect to another network, and a stale "connected" after `begin()` (review S-M1, S-L3) |
| `coords` | malformed and out-of-range coordinate pairs, then a good one (rule 30) |
| `firstrun` | an erased panel through every step, every close, SKIP and keyboard key; then Wi-Fi without a location, a forgotten network with a password, and a configured device (rule 40), plus layout positions whose right value is arithmetic (rules 26, 27); every other screen refused; a Wi-Fi connect that completes late; an empty scan and a hidden network by name |
| `feeder` | a stored feeder URL with `user:pass`, on the settings row and the first run's step: never shown, kept when saved unchanged (review S-L4) |
| `keys` | every settings key is `SET_KEY_W` wide, one line high, and neither dotted nor wrapped; all 26 are found |
| `refuse` | each text editor refuses a bad value in place, keeps the editor open, and clears a refused password from its field |
| `tabs` | the four settings tabs: 128 x 52 at x 184/312/440/568; each shows its two cards inside x 24..775, y 84..463, and no other; nothing scrolls; the selected tab marked by its bar and by colour; no row overflows its card's 334 px; nothing below the pages; WEB ACCESS and ABOUT values; ABOUT's whole base-map credit wrapped to two 13 px lines and its ODbL line to one, inside the card; a switch flushes at most 312,384 px over at most 8 areas, a re-tap 0 px (rule 8); the tab kept across a close and an editor's return |
| `banner` | the open-console banner reads WEB CONSOLE OPEN · SETTINGS › NETWORK and every codepoint is in its font |
| `otanotice` | the OTA notice: showing it flushes the whole screen, 384,000 px, inside the call, from 1 invalidated area; the card is 384 x 150 at 208,165-591,314, a box worked out from the constants and font line heights; every pixel outside that box is exactly black, also over a toast; the card's padding is C_SURF and the title's and body's rows each hold at least 200 px of ink; showing it again flushes 0 px; hiding it flushes 0 px inside the call and the next refresh restores the previous frame byte for byte |
| `discraise` | nothing in the scope changes z-order at runtime (CLAUDE.md rule 19): the scope's children are, bottom to top, exactly 9 chrome objects, the rose N E S W, all 40 blip holders, the three range numerals and the ISS, and stay those objects in that order; one new aircraft, three in one poll, the ISS appearing, a new aircraft while it is shown and a pool filled to 40 one per tick never store an invalidated area holding the disc, 183,23-616,456, never flush 188,356 px and never flush a bbox covering the disc; as many holders shown as aircraft drawn and the rest hidden; 0 px inside the disc with nothing changing, at 6 and at 40 aircraft (rule 8); with the pool full, a replaced aircraft waits one tick (39, then 40 shown), as before |
| `cloudcredit` | adsb.lol's ODbL credit: hidden on the local feeder, shown on the cloud at the box computed from `config.h` (12,7-179,19), its ink inside it, 3:1 contrast, 20 px clear of the open-console banner; then rule 8 -- ticks with the source held flush 0 px in that box, and each flip repaints it once |

`--firstrun STEP` renders one first-run screen: `wifi`, `wifiempty` (a scan
that found nothing), `ssid` (OTHER's network-name editor), `wifipass`,
`location`, `password` or `feeder`. It starts from an erased state and gets
there through the real handlers, the same path as the `firstrun` check, so
the picture is what a finger produces. `make shots` writes all seven as
`shots/firstrun-*.bmp`.

The station underneath is a model, not a radio: `shim/WiFi.h` reproduces the
three core behaviours rule 39 depends on (auto-reconnect retrying a wrong
password, a scan refused while connecting, `scanComplete()` then answering
FAILED), written from the 3.3.10 sources. It also remembers the AP it is
associated with (`SSID()`), can hold the old link's "connected" for a moment
after `begin()` (`staleLink`), and can report an empty scan (`aps`). A check
passing here says the UI
issues the right calls in the right order; the panel still has to show that
the core behaves as modelled, so every check has a HIL item.

The harness runs as a *configured* device: its fake state has a Web & API
password, so the main screen shows no "WEB CONSOLE OPEN" banner. That banner
is a warning about one device's setup, and it would otherwise sit above the
disc in every published image. `--open-console` renders the state a device
ships in, banner included, so the banner itself can still be reviewed.

`--tab NAME` opens a settings tab by tapping it. The settings screen is four
tabs of two cards each and nothing scrolls, so four shots review all of it;
`--tab` replaced `--scroll`, which existed because the old two columns were
~630 px of content in a 352 px viewport. `--imperial` flips the whole unit system in one go, which is the only
way to check that every unit-bearing reading still fits — "155 MI" is not the
same width as "250 KM".

No display required, so a UI change can be reviewed on a machine with no
monitor attached — or by a tool. Output is a 24-bit bottom-up BMP, the same
shape `/screen.bmp` serves, so existing tooling reads both.

## Scenarios

Each one is an edge, not a pretty picture — layout bugs live at the extremes.

| # | | exercises |
|---|---|---|
| 1 | typical traffic | the ordinary case, six aircraft, one selected |
| 2 | empty sky | zero-state, which most screens are never tested in |
| 3 | squawk 7600 | red glyph, the `7600 RADIO` alert strip, red squawk value — and the sparkline yielding its slot |
| 4 | **layout extremes** | −40 °C · NW 120 km/h · −3072 fpm · FL450 · 999 kt · a 33-character operator name · a track with every field unknown |
| 5 | crowded | a full track table (`AR_MAX_TRACKS`) against 57 actually in range — decluttering under load, and the `OF 57` disclosure |
| 6 | coasting / stale | translucent glyphs, COASTING count, CLOUD fallback dot |
| 7 | no NTP | `SYNCING` in the clock's own place, rather than a plausible-looking wrong time |
| 8 | pinned target left the ring | the card and the disc disagreeing — no blip, but a populated Selected card |
| 9 | showcase | not an edge: a busy sky, coasting marks and a full Selected card, for the README images |
| 10 | cloud fallback | healthy adsb.lol traffic: `CLOUD · 3s`, no feeder rate, and the ODbL credit above the Overview card (`--scenario 9`) |

Scenario 4 is the one that earns the tool. It renders in one keypress every
value that has historically broken a layout here: the `-3072` fpm that clipped
because tabular figures make the minus sign a full digit wide, and the
`-40 °C / NW 120` weather row that needed a throwaway firmware build to see.

## What it cannot tell you

Everything about *the picture* is faithful — LVGL rasterises the same
`font_*.c` data, `lv_conf.h` is the firmware's own file used verbatim, and the
real `ui_*.cpp`, `theme.cpp`, `brandcolor.cpp`, `tracks.cpp` and `state.cpp` are
compiled in. Measurements taken here match the device.

Everything about *the panel* is absent:

- **No DMA behaviour.** Wiggle, shake, MSPI contention, repaint cost — rules 8,
  19, 20, 22 and 23 in `CLAUDE.md` are hardware findings. `/api/stalls` remains
  the only instrument for them.
- **Not the panel's colour.** sRGB on a Mac display is not the IPS. The map
  tint constants in `maptiles.cpp` were calibrated on the real thing.
- **Not cartography.** The ground is synthetic. Its *statistics* are now
  calibrated against a real z8 `dark_nolabels` mosaic — land at luma 9, water
  at 38, mean 19 — because the first version was a smooth field averaging 76
  and made the map look four times brighter than the device draws it. It still
  cannot show you a label, a coastline you would recognise, or what a style
  change does. For anything about the map *itself*, use
  `firmware/tools/tintpreview.py`, which fetches the real tiles and runs the
  real `maptiles.cpp` arithmetic over them.
- **No touch reality.** Target size in millimetres, GT911 accuracy, whether a
  thumb covers the glyph it is pressing.

Treat it as a fast, safe way to get the layout and the typography right, then
confirm anything physical on the device.

## How it is wired

```
firmware/AirRadar/src/ui/*.cpp   ─┬─▶ the firmware      (unchanged)
firmware/AirRadar/src/core/*.cpp  │
firmware/lv_conf.h                └─▶ this harness      (dev only)
```

The same sources feed both. What differs is only the platform underneath:

- `shim/` — a small `Arduino.h` (String, Serial, millis, FreeRTOS types),
  `Preferences.h` (NVS as an in-memory map), `WiFi.h` (a fixed scan list
  and a small model of the core's station, see `--check`), `esp_heap_caps.h`, `esp32-hal-psram.h`. Kept deliberately
  thin: if a new firmware file needs more Arduino than this, that is worth
  noticing, because the UI is supposed to talk to LVGL and `g_*` state, not to
  the platform.
- `fakes.cpp` — stubs the plumbing (network, flash, panel) and keeps the logic.
  Tracks ordering, dead reckoning, `scopeToScreen`, `altColorRGB` and the
  filters are the real firmware code, so the harness draws what the device
  draws. The logo cache always reports a miss, so the operator tile exercises
  its ICAO-in-brand-colour fallback — the path most aircraft take anyway.
- `scenarios.cpp` — the fake world.
- `main.cpp` — SDL window, LVGL display and pointer drivers, BMP writer.

Because `Preferences` is in-memory and never loaded from a device, harness
screenshots contain no SSID, no feeder host and no device IP, and home is the
demo location in `demo_home.h` (London Heathrow). The traffic is invented
around it. They are publishable as-is; captures off the panel are not, and no
amount of hand redaction fixes that, because the real traffic, the clock and
the distances are enough to find the receiver.

## The README images

Every image under `docs/img/`, and `flasher/social-preview.png`, comes from
here, rendered without `--open-console`. Convert the BMPs to PNG with nothing
but pixels in them (no text or time chunks); `tools/policy-check.sh` checks
that for every tracked PNG. The clock and date are the render time: harmless
on invented traffic, but it means a re-render differs in those pixels, so only
replace an image whose content changed.

```
./airradar-ui --shot panel.bmp --scenario 8                          # panel.png
./airradar-ui --shot panel-emergency.bmp --scenario 2                # panel-emergency.png
./airradar-ui --shot legend.bmp --screen legend                      # legend.png
./airradar-ui --shot panel-settings.bmp --screen settings --tab network   # panel-settings.png
for s in wifi location password feeder; do
  ./airradar-ui --shot firstrun-$s.bmp --firstrun $s                 # first-run.png, below
done
```

Where each is shown: `panel.png` is the README's hero, `panel-emergency.png`
is in the README and [`docs/SCREENS.md`](../docs/SCREENS.md) with
`legend.png` and `panel-settings.png`, `first-run.png` is in
[`docs/INSTALL.md`](../docs/INSTALL.md) and `web-console.png` in
[`docs/WEB_CONSOLE.md`](../docs/WEB_CONSOLE.md).

`first-run.png` is the four first-run shots in step order, at full size in a
2 x 2 grid with a 6 px divider in the theme's `C_SURF_HI` (1606 x 966). A
strip of four across was tried first: at page width its text was about 3 px
high.

`web-console.png` is the console page compiled from `svc/web.cpp`'s own
`htmlAppend*()` builders with placeholder settings (the demo location,
documentation-range addresses, an example network name), opened in a headless
browser at `http://airradar.local/` with every request intercepted:
`/api/state` returns scenario 8's traffic, `/metrics` returns synthetic
values and `/screen.bmp` returns `panel.bmp`. Nothing is fetched from a device
or the network. The page is 1265 px wide with Diagnostics open and the mirror
loaded; the published image is its top 606 px (the status strip, the
diagnostics, the traffic table and the panel mirror), so that it still reads
on a phone.

`flasher/social-preview.png` is the link-preview card, 1280 x 640: `panel.png`
scaled to 960 x 576 and centred on the theme's page ink (`C_INK`).

The base-map layer on its own (`--screen map`) was published as
`map-fullbleed.png` until the v7.3.0 documentation pass. It is not any more:
the synthetic ground alone shows a visitor nothing they can use.

`--map` takes the 800x480 RGB565 dump that
`firmware/tools/tintpreview.py --rgb565` writes, for a real ground instead of
the synthetic one. It fetches the provider config.h names (Esri World Dark
Gray Base since v7.3.0) and applies its tone remap; the published images
still use the synthetic ground.
