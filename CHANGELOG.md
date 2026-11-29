# Changelog

What changed in each AirRadar release, newest first. The format follows
[Keep a Changelog 1.1.0](https://keepachangelog.com/en/1.1.0/).

This file is the short version. The narrative, with what was tried, what was
wrong and how each fault was found, is [`docs/HISTORY.md`](docs/HISTORY.md),
and every entry here links to its section there. A date is given where a
release tag gives one.

## [7.3.0] - 2026-11-28

The security review. v7.3.0 was reviewed by separate Claude Code review
sessions that did not build the code; it is not a third-party audit.
[`docs/security/v7.3.0-review.md`](docs/security/v7.3.0-review.md) lists the
findings.

### Security
- A Web & API password, set on the touchscreen, 8 to 64 characters. Until one
  exists the console stays readable but refuses firmware uploads and Wi-Fi,
  network, MQTT and password changes, and shows no home position, no traffic
  list and no screen capture. Failed logins back off per address.
- Signed updates, with rollback. `/update` accepts only an image signed with
  the project key, and a broken update rolls back by itself.

### Changed
- **The map moves to Esri World Dark Gray Base**, keyless. CARTO's keyless
  tiles became an "API KEY REQUIRED" placeholder. A map cached by v7.2.6 is
  not shown; each range is fetched again from Esri.
- The cloud fallback moves to adsb.lol. A failing cloud backs off from 8 s to
  5 minutes.
- Settings has four tabs.
- No recurring flash writes apart from the map cache. Logos and routes are
  held in RAM and fetched again after a reboot, so they no longer shake the
  screen.
- `/api/state` serves callsigns without the feeder's padding.

### Fixed
- The panel rejoins its Wi-Fi by itself after a router restart or an outage.
- Wi-Fi receive buffers are capped at about 44 KB (24 buffers), where a
  burst of network chatter could take nearly 80 KB of internal memory.
- No map is fetched during first-run setup, and a Wi-Fi rejoin during a name
  lookup no longer reboots the panel.

### Added
- `/metrics` series for the map, the feed, the cloud, DNS, Wi-Fi, the
  receive pool, the heap trap and the network tasks.

Full story: [v7.3.0, the security review](docs/HISTORY.md#v730--the-security-review).
What a user can run into:
[known limitations](docs/HISTORY.md#known-limitations-in-v730).

## [7.2.6] - 2026-08-10

### Fixed
- Web console: the traffic list is bounded by the height of the card beside
  it and scrolls inside that, with its header pinned. Forty aircraft had made
  its card 1,055 px tall.
- Web console: the page declares an icon, so a load no longer asks for
  `/favicon.ico` and gets a 404.

Full story: [v7.2.6, the console stops growing](docs/HISTORY.md#v726--the-console-stops-growing).

## [7.2.5] - 2026-08-10

Thirty-one findings from a second design audit.

### Added
- NEAREST says whether the aircraft is coming: `9 KM IN 3 MIN`, or
  `OUTBOUND`.
- An hour of traffic as a sparkline, repainted once a minute.
- A newly seen emergency squawk lights the panel for a minute during quiet
  hours.

### Fixed
- Above forty aircraft the track table keeps the nearest forty, not the
  first forty in the feeder's order, and says `OF 57` when the sky holds
  more.
- A pinned aircraft that leaves the ring no longer shows a `LIVE` dot beside
  an empty disc.
- Coasting callsigns are marked by a leading `~` at full contrast.
- Tap-to-wake during quiet hours lasts; it had no timer.
- Labels dodge other aircraft and are not drawn through them.

Full story: [v7.2.5, the second audit, built](docs/HISTORY.md#v725--the-second-audit-built).

## [7.2.4] - 2026-08-10

### Fixed
- **The web installer's image never booted.** It was merged with
  `--flash-mode qio`, which patches the bootloader header. It is merged with
  `--flash-mode keep` now.
- A card's content box subtracts its border as well as its padding, so
  everything positioned from the old width lost its last two columns.

### Security
- The CSRF guard validates `Host` against the names the device answers to.
  With no panel password set, `/update` had been reachable under DNS
  rebinding.

### Added
- Units: metric or imperial as one choice, for display only. Altitude,
  ground speed and vertical rate stay in ft, kt and fpm.
- A time-zone dropdown of 27 zones, with a Custom entry.
- A bearing scale around the disc: a tick every 10°, longer every 30°.

### Changed
- The base map moved to CARTO `dark_nolabels` with a quieter tint.
- Thirty-eight findings from two design reviews.

Full story: [v7.2.4, the design review, and a tool to answer it with](docs/HISTORY.md#v724--the-design-review-and-a-tool-to-answer-it-with).

## [7.2.3] - 2026-08-08

Do not use this release's `airradar-merged.bin`: the board never boots from
it (see 7.2.4).

### Added
- A 12/24-hour clock toggle, on the panel and in the web form. It defaults
  to 12-hour.

### Fixed
- The range stepper's left arrow stepped up.
- The `?` and the cog: their touch targets overlapped each other and reached
  into the Selected card.

Tried and reverted: a precipitation radar overlay from RainViewer.

Full story: [v7.2.3, the clock, and two things that were never tested by hand](docs/HISTORY.md#v723--the-clock-and-two-things-that-were-never-tested-by-hand).

## [7.2.2] - 2026-08-08

Do not use this release's `airradar-merged.bin` (see 7.2.4).

### Added
- A °C / °F toggle. Display only: `/api/state` and MQTT stay Celsius.
- A legend entry for the operator tile's ICAO-in-brand-colour fallback.

### Fixed
- The weather row: the degree sign sat on the wind glyph. Both icons are
  regenerated at 16 px and the temperature drops to `font_body18`.
- The legend: five faults at once, among them a scrim the clock read
  through and a hint printed over the wordmark.

Full story: [v7.2.2, the weather row and the legend](docs/HISTORY.md#v722--the-weather-row-and-the-legend).

## [7.2.1] - 2026-07-31

Do not use this release's `airradar-merged.bin` (see 7.2.4).

### Fixed
- The intermittent whole-screen shake. Every write to the flash cache
  starves the display. The route cache is written every 15 minutes, not
  every 60 s, and logos one per 45 s: about one shake every 75 seconds
  became one every 76 minutes. A mitigation, not a cure.
- `WiFi.setSleep(false)` is re-asserted after every reconnect.

### Added
- The stall detector gained the `rtcache` and `deadreck` stages.

Full story: [v7.2.1, the shake](docs/HISTORY.md#v721--the-shake).

## [7.2.0] - 2026-07-31

Do not use this release's `airradar-merged.bin` (see 7.2.4).

### Fixed
- The internal-heap drain. Free internal SRAM fell about 72 B/s from boot,
  because network tasks leaked a JSON buffer on every run, the ISS task
  every 15 s. After the fix: 0.23 B/s across a 21-hour soak.
- The intermittent display glitch. Every newly seen aircraft repainted the
  whole scope. Worst repaint 53% of the screen, now 11%.
- `LV_INV_BUF_SIZE` raised from 32 to 64.
- V/S no longer clips.

### Added
- The operator tile falls back to the ICAO code in the airline's brand
  colour when no logo exists.
- Diagnostics: `GET /api/stalls`, `GET /api/heapwalk` and block-level heap
  metrics.

Full story: [v7.2, the measurement release](docs/HISTORY.md#v72--the-measurement-release).

## 7.1

The design pass.

### Changed
- The disc grew from 196 to 212 px and the cards shrank from 184 to 168 px.
  Eight type faces became six, with tabular figures frozen into Inter.
- An aircraft with no altitude is ivory. Red belongs to emergency alone.
- Maps, logos and routes persist to flash. The map is on screen 5 s after
  boot.
- The web console was rebuilt as a desktop console with a live status strip
  and a traffic table.

### Fixed
- Saving a Wi-Fi setting wrote an empty password over the stored one.
- The CSRF guard was a substring match.

Full story: [v7.1, the design pass](docs/HISTORY.md#v71--the-design-pass).

## 7.0.1

The memory-starvation round.

### Fixed
- The wiggle had returned and the device was rebooting itself. Four causes:
  a flag write that repainted the whole map four times a second; a 96 KB
  draw buffer that starved mbedTLS; a setting that disabled LovyanGFX's
  per-row copy; and carrier names taken only from the feeder's database.
- Free internal heap went from 17 KB to 159 KB, and weather and routes came
  back.

Full story: [v7.0.1, the memory-starvation round](docs/HISTORY.md#v701--the-memory-starvation-round).

## 7.0

The LVGL rewrite.

### Added
- A full port to an LVGL 8.3 application under `firmware/AirRadar/`:
  anti-aliased type, a dark base map, altitude-coloured aircraft glyphs,
  airline logos, adsbdb routes, Open-Meteo weather, the ISS, night mode,
  filters, favourites and a watchlist.
- Home Assistant MQTT discovery, a JSON API, `/screen.bmp`, `/metrics`,
  `/api/probe` and OTA.
- One-click install through ESP Web Tools.

Full story: [v7, the LVGL rewrite](docs/HISTORY.md#v7--current-the-lvgl-rewrite).

## Earlier versions

- **6**: layout redesign; airplane glyphs replace arrows; an emergency flash.
  [History](docs/HISTORY.md#v6--layout-redesign-immediate-mode-root-airradarino)
- **5**: a tappable range pill (50, 100, 150, 250 km) and an on-device
  network screen. [History](docs/HISTORY.md#v5)
- **4**: the glass edition: card layout and the altitude colour ramp; 4.1
  added the local feeder, polled first. [History](docs/HISTORY.md#v4--glass-edition)
- **3**: the touch edition: Wi-Fi provisioning, aircraft selection, a web
  config page. [History](docs/HISTORY.md#v3--touch-edition)
- **2**: the ATC scope rewrite: event-driven rendering ended the screen
  wiggle. [History](docs/HISTORY.md#v2--atc-scope-rewrite)
- **1**: first light on the Waveshare panel.
  [History](docs/HISTORY.md#v1--first-light-inspired-by-mirko-pavleskis-crowpanel-ads-b-project)

[7.3.0]: https://github.com/MrRonco/AirRadar/releases/tag/v7.3.0
[7.2.6]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.6
[7.2.5]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.5
[7.2.4]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.4
[7.2.3]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.3
[7.2.2]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.2
[7.2.1]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.1
[7.2.0]: https://github.com/MrRonco/AirRadar/releases/tag/v7.2.0
