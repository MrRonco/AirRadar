# Version history

This file runs oldest first: the newest release, [v7.3.0](#v730--the-security-review), is the last section.
What a user of it can run into is under [Known limitations in v7.3.0](#known-limitations-in-v730).
A short list of changes per release is in [`CHANGELOG.md`](../CHANGELOG.md).

## v1 — first light (inspired by Mirko Pavleski's CrowPanel ADS-B project)
Ported to the Waveshare panel: new RGB pin map, CH422G expander init, board settings
(16 MB / OPI PSRAM), UART-switch flashing fix. Worked, but the whole screen wiggled.

## v2 — ATC scope rewrite
Root-caused the wiggle: 40 fps sprite pushes + RGB DMA = PSRAM bandwidth contention,
plus WiFi modem-sleep bursts. Moved to event-driven rendering (persistent targets,
dead reckoning between polls, trails, coast/drop lifecycle) and `WiFi.setSleep(false)`;
`freq_write` 16→14 MHz. Rock solid. Green phosphor aesthetic, big 12h clock.

## v3 — touch edition
GT911 enabled (with controlled reset pinning I2C 0x5D — address otherwise randomizes
per power cycle). WiFi provisioning with scan list + 3-layer keyboard, NVS persistence,
tap/arrow aircraft selection with detail panel, coordinate numpad, gear menu, web
config page + mDNS. Deliberately no OpenSky credential screens (airplanes.live is
keyless; OpenSky OAuth2 + credit limits would be strictly worse).

## v4 — glass edition
Tech Talkies card layout, slate/cyan glassmorphism (per-pixel frost compositing into a
full-screen chrome sprite, built once at boot), FreeSans typography, amber/cyan/violet
altitude ramp. v4.1 added the local feeder: local-feeder-first polling at 2 s with
airplanes.live fallback at 8 s, `seen_pos` staleness guard, live source tag.

## v5
Symmetric card layout; age + source on separate lines; tappable range pill
(50/100/150/250 km, dynamic ring labels); local-time-only clock; NETWORK screen
(DHCP/static IP/GW/mask/DNS on-device, reboot-to-apply); bottom bar removed; web page
gained Wi-Fi and Network sections; stacked SELECTED/AIRCRAFT card title; centered
headers; numpad recentered; `<` backspace.

## v6 — layout redesign (immediate-mode, root AirRadar.ino)
Settings card removed from the radar; both columns mirrored top-to-floor; time moved
bottom-left, cog → full-width SETTINGS button; HOME in the Overview header; airplane
glyphs replacing arrows; emergency flash; the first satellite/CARTO base experiments.
Kept as the reference for proven data + hardware logic once v7 took over the UI.

## v7 — current: the LVGL rewrite
Full port to an LVGL 8.3 application (`firmware/AirRadar/`) chasing "past esp32flight":
anti-aliased Inter/JetBrains-Mono type, CARTO dark base map with city labels, animated
altitude-coloured aircraft glyphs, operator monogram + real airline logos (FATFS-cached),
adsbdb routes, Open-Meteo weather, ISS overhead, night mode, filters/favourites/watchlist,
Home-Assistant MQTT discovery, JSON API + `/screen.bmp` + `/metrics` + `/api/probe` + OTA.
Data core (feeder-first, dead-reckon, coast/drop) ported intact from v6.

First live hardware session settled a chain of physics: RGB panel wants byte-swapped 565;
LVGL draw buffer in internal SRAM but its heap in PSRAM; one TLS connection at a time or
mbedTLS starves; change-cache every widget write to stop redraw-vs-DMA wiggle; ISS on
plain HTTP to dodge an esp-tls leak. See `docs/V7_PORT.md` for the full findings, and
`firmware/BUILD.md` to build/flash. Installs one-click via `flasher/` (ESP Web Tools).

### v7.0.1 — the memory-starvation round
A second live session found the wiggle had returned *and* the device was silently
rebooting itself. Metrics forensics (plus a controlled quiet-vs-busy experiment, because
polling `/metrics` perturbs the very heap it reports) showed internal SRAM falling ~66 B/s
from boot, hitting a fragmentation cliff — 30 KB free but only a 10 KB largest block —
and latching at ~17 KB, permanently below the 45 KB TLS floor. Everything optional was
shed forever: no routes, no weather, no new logos. Airline logos still appeared, which is
exactly why the symptom looked like a data bug rather than a RAM bug — they load from the
FATFS cache with no TLS.

Four root causes, all distinct: (1) `setHidden()` wasn't change-cached and LVGL flag
writes invalidate unconditionally, repainting the whole map 4×/s — the wiggle;
(2) the 96 KB internal draw buffer was starving mbedTLS, and below the floor every
optional fetch still spawned a 12 KB-stack task just to find the gate shut, which was
itself the fragmentation engine; (3) `setSwapBytes(true)` silently disabled LovyanGFX's
per-row `memcpy`, making every flushed pixel an individual store into the PSRAM
framebuffer; (4) carrier names came only from the feeder's FAA/Transport-Canada database,
so foreign registrations had none — while adsbdb was returning `airline.name` in a
response we were already fetching and filtering out.

Result on hardware: free internal heap 17 KB → 159 KB, largest block 10 KB → 65 KB,
minimum-ever 124 B → 51 KB, weather and routes alive again. Routes also now walk the
visible list instead of resolving for the selected aircraft only.

### v7.1 — the design pass
Acted on an internal design audit, which scored the panel 3.9/10 against the
owner's brief. Headline finding: the radar was not the hero of its own display — the
SETTINGS button measured 7.26× denser and 14.7× brighter than the entire scope,
and chrome outweighed the disc 1.26 : 1 by area. It is now 0.82 : 1.

Geometry and type. Disc 196 → 212 px (+17% area); cards 184 → 168 px, tangent
with an 8 px gutter so they no longer overlap the circle and can stay opaque;
weather moved off its floating pill into the Overview card, which vacated the
vertical axis and made the compass-ghost bug structurally impossible; clock,
range stepper and a bare 26 px gear share one bottom band. Eight type faces
became six, values went 20 → 22 px to clear the 16-arcmin ISO 9241-303 floor at
650 mm, and tabular figures were frozen into Inter with `pyftfeatfreeze` so live
numbers stop shimmying as digits change.

Measured, not stylistic. Card shadows bought 1.009:1 of contrast for a 3,362 B
uncached buffer plus two blur passes per card per repaint — deleted. `OPA_CARD
216` forced `LV_COVER_RES_NOT_COVER`, recompositing the screen root under every
1 Hz label, for a 1.057:1 difference — cards are opaque. Dropping `clip_corner`
from the scope removed the same penalty again.

Safety. `altColorRGB`'s unknown-altitude branch returned `0xff6472` — byte
identical to `C_RED`, so an aircraft with no altitude was indistinguishable from
a 7700 squawk. Unknown is now ivory; red belongs to emergency alone, and the
ramp is luminance-ordered so it reads without a legend.

Caching, on the owner's suggestion. The stitched map only depends on
{lat, lon, range}, yet was re-fetched from CARTO every boot — 15 TLS handshakes
on the one subsystem that fails under heap pressure. Maps, logos and routes now
all persist to FATFS. The map is on screen 5 s after boot, before Wi-Fi
associates.

Web console. Rebuilt from a 452 px mobile settings form into a desktop console
with a live status strip and traffic table. Two defects found during the review
and fixed: `handleWifi` wrote an empty password over the stored one because the
field renders blank by design, and the CSRF guard was a substring match that
`http://airradar.local.evil.com` would pass.

## v7.2 — the measurement release

Two bugs that had each survived multiple wrong explanations, both closed by
building an instrument instead of arguing.

**The heap drain.** Free internal SRAM fell ~72 B/s from boot and never
recovered; after ~25 minutes the largest free block dropped below what an
mbedTLS handshake needs and every optional fetch was shed for the rest of the
boot. Cause: `vTaskDelete(NULL)` never returns, so a `DynamicJsonDocument`
declared in a task function never runs its destructor. `issTask` leaked 1,088 B
on every 15 s poll — 72.5 B/s against 72.7 measured. `wxTask` had it too, and
`routeTask` on four separate exit paths. Found by adding block-level heap
accounting (only ~0.2 new allocations per feeder poll against ~200 B lost, so
the leak was one ~1.1 KB object every 10–15 s, not many small ones), then
dumping surviving blocks with `heap_caps_walk` — whose contents read
`iss_position.latitude`, one per poll. Confirmed over a 21-hour soak at
0.23 B/s with zero shed fetches.

It hid for three sessions because `g_heapDeltaIss`/`g_issRuns` were declared,
published to `/metrics` and never incremented, so "ISS contributes exactly 0"
was a hardcoded zero read as a measurement.

**The display glitch.** `blipBuild` called `lv_obj_move_foreground()` twice per
new aircraft to keep the ISS marker on top. That resolves to
`lv_obj_invalidate(parent)`, and the parent is the 424×424 disc — so every newly
seen aircraft repainted the whole scope plus the Overview card, ~200,000 px and
~120 ms. The ISS is hidden except for a few passes a day, so almost all of it
reordered an invisible object. Worst repaint 53% → 11%, worst duration 129 ms →
60 ms. `LV_INV_BUF_SIZE` also raised 32 → 64, since overflow makes LVGL discard
every pending area and repaint the entire screen.

Three hypotheses died along the way — observer polling, TLS handshake load,
logo decode — each plausible, none measured. `/api/stalls` found it in two
readings. The lesson is rule 21.

Also in v7.2: the operator tile falls back to the ICAO code in the airline's
brand colour when no logo exists (general aviation, cargo, private), 65
verified carriers plus a deterministic hue for the rest; V/S no longer clips
(tabular figures make the minus sign a full digit wide, so "-3072" needed
71.2 px in a 64 px column); new diagnostics `/api/stalls` and `/api/heapwalk`.

## v7.2.1 — the shake

The remaining display glitch turned out not to be rendering at all. Every FATFS
write starves the panel DMA: flash and PSRAM share the MSPI bus, and
`CONFIG_SPI_FLASH_AUTO_SUSPEND` is disabled in the prebuilt arduino-esp32
libraries, so a write cannot be suspended to let cache traffic through. A
2,592-byte logo cost 222 ms of blocked bus; the 9 KB route table cost 327 ms.

The tell was the owner's own description — "the entire screen shakes" — which
distinguishes DMA starvation from a local repaint tear and eliminated six
hypotheses in one sentence. The measurable signature is a long stall with **zero
pixels flushed**, invisible to every repaint metric built up to that point.

Cost is fixed overhead rather than bytes, which means chunking a small write
makes it worse: copying the map's chunked pattern to the route table turned one
327 ms stall into four of ~150 ms, and was reverted. Frequency is the only lever
at these sizes. Route cache went to 15 minutes, logo saves to one per 45 s.
Measured over 7.6 hours: logo stalls fell from 4 per 5 minutes to 6 in the whole
run, route stalls to zero.

Also in v7.2.1: `WiFi.setSleep(false)` is re-asserted after every reconnect
(rule 2 was being applied once, at boot, while `setAutoReconnect(true)` silently
re-associates), and the stall detector gained the `rtcache` and `deadreck`
stages that had been blind spots.

## v7.2.2 — the weather row and the legend

No new subsystems; two pieces of the display that had drifted out of shape.

**The weather row.** The Overview card's top row is 136 px of card content and
it was carrying four things: a 22 px weather icon, the temperature in
`font_val22`, a 22 px wind glyph and the wind reading in `font_body18`. Measured
against LVGL's per-glyph rounding, the worst case wanted 187 px — so on an
ordinary day the degree sign sat on the wind glyph, and there was no arrangement
of those parts that fit. Both icons are regenerated at 16 px (`genassets.py`
emits from the same 22-unit drawing at a size constant, holding the stroke at
1.5 px of *output* so the pen does not thin as the glyph shrinks), and the
temperature drops to `font_body18`, which is what buys the room for both.

The row came out of it with one grammar: every reading is a VALUE in
`font_body18` and a QUALIFIER in `font_micro13` — 24 / °C, NW / 8. Baselines are
derived from each face's `line_height - base_line` rather than nudged, and the
icons centre on the body18 line box. The wind block's internal gaps are the only
thing not fixed: flat gaps are wrong at both ends, so they take what the two
readings leave behind, clamped to 2–6 px. Verified on hardware at both extremes,
including a probe forcing -40 / NW 120.

Also new: a **°C / °F toggle** (`tempf`, panel and web). It is a display
conversion only — `g_wx.tempC`, `/api/state`'s `temp_c` and MQTT stay Celsius,
because flipping a display preference should not change what the API means.

**The legend.** Five things were wrong at once. The scrim was 236/255, so the
clock, the range pill and any bright callsign read straight through the text.
"tap anywhere to close" was positioned at a hardcoded offset narrower than
"LEGEND" actually sets, and printed over the wordmark. The sample gutter was
34 px against a 40 px "FL350" sample. Every marker had its own left edge and its
own vertical nudge. And row pitch snapped to two buckets — 34 px for one line,
48 for anything else — which gave a three-line entry 9 px of air and a two-line
entry 22, the reason the columns looked ragged.

The scrim is opaque, the subtitle is measured from the title and sits on its
baseline, the gutter clears its widest sample by 10 px, markers share one edge
and centre on the first line of their description, and entries take their
measured height plus a fixed gap with the intra-entry line spacing set smaller
than that gap. Columns are even, there is a hairline under the masthead, and the
copy is tightened throughout. One entry added — the operator tile's
ICAO-in-brand-colour fallback, encoded since v7.2 and never explained, drawn
through `brandColorFor()` so the sample cannot drift from the real tile.

## v7.2.3 — the clock, and two things that were never tested by hand

**A 12/24-hour clock toggle** (`clk24`, panel and web, defaults to 12-hour so an
existing device looks exactly as it did). `font_clock36` carries digits and `:`
only — deliberately, it is a tabular clock face — so the 24-hour face needs no
new glyphs, but the meridiem cannot live in the same label. It is a separate
`font_micro13` label riding the clock's baseline, hidden entirely on the
24-hour face. Both offsets are derived rather than nudged: for a CENTER-aligned
label of height H the baseline sits at `H - base_line - H/2` below the parent's
centre, so matching the two faces is the difference of those. The pair
re-centres when the hour crosses one digit to two — "9:05" is 79 px and "12:05"
is 102.

**The range stepper's left chevron stepped up.** The pill draws `‹ 250 KM ›` but
the whole 168 px widget is one click target with one handler, and that handler
passed `+1` regardless of where the tap landed. Both arrows incremented, so the
only way to a shorter range was all the way round the cycle. `uiCycleRange(int
dir)` had always taken a direction — nothing ever called it with `-1` from the
pill. The tap is now hit-tested against the pill's midpoint.

**The `?` was stranded, and the touch zones were wrong.** 24 px of air between
the two marks where the cells they sit in are 10 px apart: both are centred in a
notional 26 px cell and neither fills it, so the cell gap and the visual gap
were never the same number. Position is now derived from the gap you see.

The touch layout underneath was worse than "spread out for safety". Two 26 px
buttons each with a symmetric 11 px `ext_click_area` gave a 48 px target apiece,
but those targets overlapped *each other* by 11 px and both reached 10 px down
into the Selected card — so taps near the card's top-right corner opened
Settings. Touch is now a separate pair of plates that tile the corner, meeting
in the middle of the visual gap and stopping at `CARD_TOP_Y`. Separating the
mark from the plate is the whole fix: centring a 12 px glyph in a 48 px target
is what forced the pair apart to begin with.

**Also tried and reverted: a precipitation radar overlay.** RainViewer's public
tiles are live and free, and the plumbing worked — disc-only composite into a
separate presentation buffer so the flash-cached map stays clean, 1.25 MB of
PSRAM only while switched on, partial invalidation so a frame change repaints
the disc rather than the panel. Two findings are worth keeping even though the
feature is gone. The public tiles stop at **zoom 7** — z8 and above return a PNG
that reads "Zoom Level Not Supported", which a naive fetch will happily paint
onto the scope. And the most common colour in the feed is *not* ground clutter,
as the first implementation assumed; it is the light-precipitation band, and
dropping it leaves a scatter of disconnected dots instead of weather. It was
removed because it did not look good enough on this display, not because it did
not work.

## v7.2.4 — the design review, and a tool to answer it with

Two reviewers went over every screen and returned 40 findings. The owner picked
36 of them. What made the batch possible at all was built first.

**The desktop harness** (`desktop/`). On the device, looking at a layout costs a
compile, an OTA flash, a reboot and a `GET /screen.bmp` — three minutes, with
the panel physically present and free. Seeing a state that is not currently
happening meant flashing firmware with the state hardcoded, and one of those
probe builds boot-looped the device badly enough to need USB recovery. The
harness compiles the real `ui_*.cpp`, `theme.cpp`, `tracks.cpp` and `state.cpp`
against SDL2 on a Mac, using the firmware's own `lv_conf.h` verbatim, so LVGL
rasterises the same `font_*.c` data and measurements taken there match the
device. Seven scenarios — including `-40 °C / NW 120 / -3072 fpm / FL450` and a
33-character operator name — render headless in under two seconds. It caught
two of this batch's own bugs before they reached the panel. It says nothing
about DMA, panel colour or touch; `/api/stalls` remains the only instrument for
those.

**A rank system for `font_micro13`.** One 13 px face was carrying thirteen
unrelated jobs on the main screen — grid keys, operator name, airframe,
registration, date, feed source, feed rate, scope callsigns, range value, IN
RANGE, NEAREST, the emergency string and the PM marker. Below 18 px all thirteen
have the same rank. Rather than add a font, the two axes already free were spent:
letter-spacing says what kind of thing a string is, colour says how much it
matters. `C_MUTE` had been defined and documented in `theme.h` since v7 and
never once used; it is the missing third rank.

**Hue stopped doing two jobs.** Watchlist gold `#ffd77a` and altitude amber
`#ffc061` are the same colour at two metres, twenty pixels apart. The watchlist
is marked by form now — brackets — and hue means altitude alone.

**The weather row became two tokens instead of one string.** It only reads as
two groups if the gutter between them beats the gaps inside them; the old code
spent its slack evenly on both wind gaps and fixed the gutter at 6, so at
`-40 °C / NW 120` every space on the row was between 2 and 6 px. Inner gaps are
fixed small, the gutter takes everything left, and when even that is not enough
the unit *letter* is dropped — the degree ring stays, and which unit you are in
is a setting you chose.

**The map became a ground.** `dark_nolabels` instead of `dark_all`: CARTO's
labelled tiles put place names at z9–z11 under a 424 px disc already carrying
glyphs, callsigns, three range numerals and a crosshair, and at reading distance
a 7 px town name is not legible, only textured. The tint lift dropped from ×1.6
to ×1.1 for the same reason.

That change also exposed a trap worth more than the change itself: the map cache
key was `lat,lon`, so any device with a warm cache would have kept serving the
**old** map forever. The fetch never runs, so there is no error and nothing to
notice. The key now carries `AR_MAP_RECIPE`.

**A graduated bearing scale.** The panel could always show you that something
was north-east; it could not tell you it was on 038. A tick every 10°, longer
every 30°, engraved as *pixels* into the map buffer after the coverage lens —
36 ticks in the clip container's child list would cost something on every disc
repaint (rule 19), while a pass over a 19,000 px annulus on core 0 at map-build
time costs nothing afterwards. Anti-aliasing is analytic rather than
supersampled. The four cardinals are deliberately skipped so the scope still has
its axes with the map switched off, and the orphaned "N" was promoted: it now
sits inside the ring with E, S and W at one radius, four marks reading as one
system instead of one mark reading as a leftover.

**And the label declutter learned that two questions are one question.** The
range numerals were tested against a 93 px callsign-sized box when a numeral is
24 px wide, which with three of them reserved instead of two started silently
eating real callsigns. Correcting it immediately produced a label flipping
straight into its neighbour, because `blipLabelSide` chose the side from the
disc edge and the numerals alone and knew nothing about what had already been
placed. Whoever decides *whether* a label appears has to decide *where*: the
declutter pass now tries both sides against real rectangles and carries its
answer forward. Closer targets win contested space.

## v7.2.5 — the second audit, built

Two reviewers went over thirteen panel states and the web console again, with
the previous round's 38 fixes ruled out in advance. Thirty-one of their
findings are implemented here. Two were withdrawn and the reason is the most
useful thing in this release.

**A premise I invented, and what it cost.** The brief handed to both reviewers
said the panel is *"read from 1–3 metres, ambient-glanced… nobody leans in."*
Nobody had measured that. It is a desk display, read from about 0.9 m, and the
largest finding of the audit — that `font_micro13` at 2.9′ sits below the
human acuity limit and most of the panel is therefore unresolvable — was an
artefact of the invented distance. At 0.9 m it is 6.5′: small, but legible.
Six source comments had already absorbed the wrong number as fact. `CLAUDE.md`
now carries a measured *"How it is actually read"* table so the next person
inherits a number rather than an assumption, and the useful inversion is that
at desk distance the display has headroom for **more** information, not less.

**The panel stops asserting things that are not true.** Above forty aircraft
the track table kept the first forty *in the feeder's JSON order* — so the hero
count pinned silently and `NEAREST` could name the wrong aircraft, because the
genuinely closest one was discarded if it appeared forty-first. It keeps the
nearest forty now and says `OF 57` when the sky holds more. A pinned aircraft
that leaves the ring stops showing a cyan `LIVE` dot beside an empty disc. The
web console's `IN RANGE 13` no longer sits beside `HEARD 9`, two numbers that
could not both be true. And coasting callsigns, which measured **2.04:1**
against the map, are marked by a leading `~` at full contrast instead —
because the state where the panel shows a dead-reckoned guess is exactly when
you need to read which aircraft it is.

**It says whether anything is coming toward you.** `NEAREST 23.0 km SE` is a
scalar; it cannot tell an aircraft overhead in four minutes from one that left
twenty minutes ago. Three cosines over data already in `Track` turn it into
`9 KM IN 3 MIN`, or `OUTBOUND`. No network, no PSRAM, no flash, no new glyphs.

**And it remembers an hour.** A 60-byte ring and a 1-bit canvas, repainted
once a minute — three orders of magnitude below the repaint that caused the
v7.2 glitch, and nothing written to flash. It shares the emergency strip's
slot, so it appears only when nothing is wrong.

Also: tap-to-wake during quiet hours used to last under a second (the wake had
no timer, so the next 1 s tick blanked the panel again unless a finger was
still on the glass), and a newly seen emergency squawk now lights the panel for
a minute at 03:00. Labels dodge other aircraft rather than being drawn through
them. The emergency strip names the squawk — `7600 RADIO` — instead of leaving
the reader to translate it. The CARTO attribution, defined since the map
landed and never once drawn, is now in the gutter below the disc. "Panel
password" was renamed **Web & API password**, because it never locked the
panel. The console works on a phone, its destructive button went from 2.87:1 to
6.99:1, and clicking a row in its traffic table now selects that aircraft on
the panel.

Four defects in this release were introduced by the work in it and caught
before shipping: a disclosure that compared two counts measuring different
populations, a coordinate guard that validated only the first character (so
`12,34` still moved the radar), a wind icon with two owners fighting over its
visibility, and a sparkline hidden by any single coasting aircraft. Three of
the four were found only on the hardware.

## v7.2.6 — the console stops growing

Two small things in the web console, both of the kind that only show up once
someone else looks at the page.

**The traffic list was the only element on the page sized by the sky.** Forty
aircraft made its card 1,055 px tall next to a 360 px panel mirror, so the page
ran on for 700 px of empty column and everything below the fold moved position
depending on how busy the afternoon happened to be. It is now bounded by the
height of the card beside it and scrolls inside that, with its header pinned.

The mechanism is worth recording, because the obvious fix does not hold: a
`max-height` in pixels is a guess that drifts with the window, and the card it
is matching is sized by an image whose height depends on the column width. The
row is stretched instead and the scroller is *absolutely positioned* inside the
traffic card — an absolutely positioned child contributes nothing to its
parent's intrinsic height, so the row is sized by the mirror alone and the list
takes whatever that turns out to be. No JavaScript and no measured constant, so
it re-matches on a resize by itself. Below 901 px the rule is off: a phone has
no second column to match, and a vertical scroll nested inside a page scroll is
a trap.

**Every page load asked for `/favicon.ico` and got a 404**, which put a red
error in the console of anyone using this page to debug their own network — a
false lead on a page whose entire job is diagnosis. The fix is to declare an
icon so the request is never made, rather than add a route to answer it: a
route would cost a handler and a payload on every tab. It is an inline SVG data
URI, three circles and a dot, 363 bytes, no flash and no second request.

## v7.3.0 — the security review

Every release before this one was reviewed for how it looked and how it
behaved on the panel. None had been read by a reviewer trying to break it.
This one was, and it is the first release built entirely to separate
reviewers' findings rather than to a symptom on the desk.

**Who the reviewers were.** Separate Claude Code review sessions that did not
build the code, working to the written process in
[`TESTING.md` §7](TESTING.md#7-independent-review). Every finding was
re-checked until none above LOW was open. This is not a third-party audit.
The findings this section cites by id (R2-1b, L-5 and the rest) are listed
with their severity and status in
[`security/v7.3.0-review.md`](security/v7.3.0-review.md).

**Three passes, independent of each other and of the builders.** A security
reviewer, a code reviewer and a leak hunter each read v7.2.6 on their own,
without touching the device. In the firmware and the flasher they returned
three HIGH findings and about sixteen MEDIUM ones once duplicates were merged.
The three HIGH were these. The web console was open by default, so any client
on the LAN could flash firmware, forget the Wi-Fi or rewrite the network
settings. A 68-byte PNG made LovyanGFX's decoder read out of bounds, reachable
from a forged map tile or airline logo. And a failing map fetch respawned its
TLS task on every pass of the loop, 40 spawns a minute. The MEDIUM findings
were the quieter kind: console XSS from feeder and route strings, which the
route cache then kept; a slow client able to freeze the panel before
authentication ever ran; a heap-dump endpoint that could return secrets; OTA
with no authenticity check; and caches that trusted whatever they were
handed, forever. The leak hunt was a separate track. It found personal data
in published images and in the repository's history, three findings of it
HIGH, some at HEAD and some only in old commits.

**What the owner decided.** The console stays usable without a password, but
everything that changes what the device runs, where it connects or who can log
in is refused until one is set, and the first password can only be set on the
touchscreen. A web route that could set it would let whoever found the
console first lock the owner out. Read-only pages and `/save` stay open.
(Pinning an aircraft stayed open too at first; later review rounds put it,
the traffic list and `/screen.bmp` behind the password, R2-S6 and R3-S3.) OTA gets both fixes now, rollback and signing,
rather than one per release. History was to be rewritten, but only after this
release had merged and soaked, and only with the owner's go-ahead. It was, on
2026-11-28 (the last line of this section).

**What changed.** The work ran as three parallel packages in separate
worktrees, each test-first: every fix began with a test that failed against
v7.2.6. The decisions moved into a new host-testable layer, `src/logic/`,
which held 263 host tests (241 on the logic layer, 22 linking the real
`core/` and stream code) over 31 files when these packages merged, each above
96% line coverage, under ASan and UBSan. By RC11 it was 585 + 44 tests over 52
files (see "What RC11 showed").

- *The console.* A panel banner, WEB CONSOLE OPEN · SETTINGS › NETWORK,
  stays up until a password exists, and passwords are 8–64 characters. Failed
  logins back off per address, from 30 s to 15 minutes; the touchscreen is
  never locked out. Every upstream string is escaped, the page runs under a
  nonce CSP, and every response carries frame and sniffing headers.
  `/api/probe` is POST-only, cross-site fetch metadata is refused, and
  `/api/heapwalk` exists only in bench builds. A request is handed to the
  core's parser only once it has fully arrived, within size limits and 2 s,
  so a slow client no longer holds the loop. `/api/config` now uses the same
  whole-string validation as `/save` (rule 30), and saving it no longer
  erases the MQTT credentials.
- *OTA.* Images must be signed with the release key, and the device withholds
  the signature from the hash it checks (rule 32). Rollback works for the
  first time: the core had been confirming every image before `setup()` ran,
  so a broken update was always the only update (rule 31).
- *Network input.* Every PNG is validated before it reaches the decoder. Feed
  numbers must be finite and on the globe, and strings are held to their
  alphabets at parse, so a hostile callsign or airline name never reaches
  the console or the route cache. The feed is streamed one aircraft at a
  time, so a busy sky no longer overflows into the cloud fallback and sends
  the home position to a third party (rule 36). Every upstream body has an
  overall deadline, and the map task hands the TLS slot to the feed between
  tiles.
- *Caches.* Map and logo files carry a record of what they hold, written in
  the same pass (rule 37); a failed decode is never stored; `/lg` is capped
  at 512 files; the route table is owned by the loop; and the cache
  partition is formatted only when it is genuinely blank (rule 38). Map
  fetches back off to once an hour. (Later in the release the logo and route
  files went altogether: see "And then it stopped writing to flash", below.)
- *The public repository.* Every image in `docs/img/` was replaced. Real
  captures came out, and harness renders on synthetic traffic at a public demo
  location went in. Host paths were taken out of the font headers and out of
  release binaries, which are now built by `tools/release-build.sh`. ESP Web
  Tools is vendored into the flasher with a CSP and published SHA-256 hashes,
  where it used to load from a CDN. A policy check, `tools/policy-check.sh`,
  holds all of it in place. The legacy v6 sketch is marked: never flash it.

**And the map went dark.** Two of the three packages ran into the same thing
on their own. CARTO's keyless tiles had become an "API KEY REQUIRED"
placeholder: HTTP 200, a valid PNG, the same image for every tile (rule 35).
Before this release, a device would have stitched fifteen of them and kept
the result forever. v7.3.0 recognises the placeholder, refuses it and never
caches it. The map now comes from Esri World Dark Gray Base, which is
keyless. A map cached by v7.2.6 is neither shown nor deleted: the boot closes
it unread, so an upgrade writes nothing to flash, and the first Esri fetch
for that range overwrites it in place. Until then the scope sits on a plain
dark ground, and `/metrics` says why. The credit under the scope is one line,
"Esri · (c) OpenStreetMap". The layer's whole copyright text is in Settings ›
System › About and in the console footer.

**And the shake came back, from a fix.** Moving the route table into
`logic/` (C6) changed when it was saved. v7.2.6 wrote it after 15 minutes
with no new route, so a busy sky deferred the save without limit; the review
asked for the 15 minutes to run from the first unsaved route instead. That
cured the deferral but made the timer a clock: every 15 minutes, all day, a
300–345 ms `rtcache` stall with zero pixels flushed, which the owner saw on
RC2 as the old whole-screen shake. The release keeps both halves: a save
after 15 minutes of quiet, or 4 hours after the first unsaved route,
whichever comes first. In steady traffic that is one stall per 4 hours. The
code review then found the case the steady-traffic tests could not show: a
new route every 20 minutes is followed each time by 15 minutes of quiet,
which brought back three shakes an hour. So the quiet save also waits an
hour after the last good one, and a sky like that saves once an hour. A
power cut loses at most 4 hours of routes, each fetched again once. A
deliberate reboot saves first. A failed save retries after 5 minutes on its
own timer, then backs off, doubling up to 4 hours. All of that was the
schedule for RC3. By the release the route table is not saved at all (below),
so none of it ships; it stays here because the trap does: a fix that moves a
write can turn a deferral into a clock.

**And the panel had the last word.** Four release candidates ran on the
owner's panel, each measured with `/api/stalls` and `/metrics` against pass
values written down before the fix (rule 27). The review itself had missed
everything that follows. It was found on the hardware, and each one went
through the same test-first and review cycle as the rest.

- *The cloud fallback had never worked.* airplanes.live refuses keyless
  requests, so the fallback moved to adsb.lol. Its first test on the panel
  then failed: adsb.lol answers HTTP/1.0 with 426, and a failing cloud was
  retried with a fresh TLS session every 2 s. The request is now HTTP/1.1 and
  framed by a strict decoder of its own, because the core's `getStream()`
  does not de-chunk. A failing cloud backs off from 8 s to 5 minutes, its
  headers have a deadline, and `/metrics` counts its failures (rule 41). On
  RC4 the panel reached CLOUD 2.2 s after its feeder went away, and was back
  on the feeder 1.1 s after it returned.
- *The whole scope disc repainted on every new aircraft,* 188,356 px at a
  time, which the owner saw as a random flicker. It had been there since
  v7.2.5. Raising the range numerals invalidated the disc (rule 19), so all 40
  blip holders are now built at boot, in z-order, and nothing is raised
  later.
- *The update notice did not hide the upload.* Flash writes starve the
  panel's DMA, and the dashboard slid and wrapped behind the card. The
  notice now blacks out the whole screen, so the fetch errors have nothing
  visible to misplace.
- *A short GET could get 414,* one time in 400: the request gate peeked an
  empty socket, the request landed, and FIONREAD then made it look like a
  head cut at a segment boundary (rule 34). The race tool gave 0 in 2,000
  afterwards.
- *Settings outgrew the screen,* so it has four tabs. A short web password
  is now refused with a reason, where before it was refused in silence.

**And then it stopped writing to flash.** The route-save schedule above made
the shake rare; it could not make it go away, because every FATFS write
blocks the memory bus the panel's DMA lives on (rules 22 and 23). Two ways of
keeping the panel fed through a write were tried on the panel first, and both
failed. Running code and constants from PSRAM (XIP) kept the CPU going, but
the panel drew 0-2 frames during each write where 7-12 were due, worse than
without it, and the owner, watching, still saw the screen shake. `esp_lcd`'s
bounce buffers could not keep up even at idle: 322 late fills where the pass
line was none, so the write test was never run. v7.3.0 therefore removes the
writes at their source. Logos (24 slots) and routes (192 callsigns) are held
in RAM only and fetched again after a reboot, one at a time as aircraft
appear. The map cache is the one recurring writer left, and it writes only
when a range has to be fetched: a first install, a new range or a new
location. Saving a setting (NVS) and installing an update still write flash,
once each, when they happen. A policy
rule, `fatfs-owner`, now refuses FATFS calls outside the map cache's code. The RC3
soak had logged 16 logo and 9 route-cache zero-pixel stalls in 21 hours; the
RC5 24-hour soak logged none of either.

**First installs found two more.** The release's first install on an erased
board, RC5, turned up two problems that a configured panel never meets.

- *The map was fetched for nowhere.* As soon as Wi-Fi joined, the map
  scheduler fetched and cached lat 0 / lon 0 at four ranges while the owner
  was typing the location on the numpad, then wiped them and fetched all four
  again for the real location during the password and feeder steps: eight
  writes of about 750 KB and a wipe, and 72 map stalls of up to 232 ms in
  `/api/stalls`. The owner: "the screen glitches, I cannot type". Now nothing
  is fetched or written until the first run is done. On RC6 and RC7 the
  console showed no map fetch, write or wipe before `[firstrun] done`, and
  the map was on screen 13-16 s after it.
- *A Wi-Fi rejoin could reboot the panel.* After a wrong network and then the
  right one, it asserted in lwIP (`udp_remove ... Required to lock TCPIP core
  functionality!`) and restarted. The core clears lwIP's DNS cache from the
  calling task, without the TCPIP core lock, whenever the IP state has
  changed since the last lookup, and with another lookup still pending that
  removes a socket from under lwIP (rule 42). It was there in v7.2.6 too; the
  soaks never saw it because the panel never rejoined during one. The clear
  is now redirected when the core is compiled, to a wrapper that takes the
  lock, and a release ELF that can still reach the bare call fails the build. On RC6 a
  clear with a lookup in flight happened once and the panel carried on; RC7
  rejoined 11 times without a reset. Making the window happen on purpose
  needs a network that never answers `adsb.local`, so the item is recorded
  as inconclusive and the fix rests on the ELF check. That check then
  stopped one build in six or seven for nothing, on byte patterns that only
  look like a call; it now decodes the real instruction stream.

**And a router restart left it offline.** On RC3 the panel dropped off the
network while other work changed the Wi-Fi, and stayed off for about six
hours, until it was power-cycled. On RC6 a router restart did it again, with
the screen still live: offline for 4.5 minutes until the owner rejoined it by
hand. The core retries only after some disconnect reasons, and AUTH_FAIL,
which a phone hotspot or a router still booting returns, is not one of them
(rule 43). The panel now rejoins its stored network itself, 30 s after the
drop, then after 60 and 120 s and every 3 minutes, never while the Wi-Fi
screen holds the radio, and a routine rejoin writes nothing to NVS. Every disconnect
is logged with its reason, and the web console, MQTT and NTP now start on a
boot that began offline, which on RC6 they never did. On RC7 a phone hotspot
was switched off and on five times: AUTH_FAIL came back every time, and the
panel rejoined unaided every time, 34-48 s after each drop. A power cut with
the hotspot off gave attempts at 30, 90 and 210 s, and the panel was back
12 s after the hotspot.

**The callsigns sat too far from their aircraft.** The feeder pads callsigns
to eight characters, and a label hung on the left of its blip is
right-aligned, so the padding showed as a 16 px gap. Callsigns are trimmed at
parse now. `/api/state` serves them unpadded too, which a script reading it
may notice.

**And the heap had a hole in it.** The RC7 24-hour soak passed every line
except one: the lowest free internal RAM fell to 744 B, then 560 B and
524 B, about once every 6-12 hours, each time beside a route's TLS fetch.
Steady free is about 152 KB, so for an instant about 151 KB more than usual
was in use. Nothing measured could name it (rule 21), so the release was
held and the firmware was given a trap: a 1 ms sampler that captures the
heap, the tasks and the TLS session at the bottom of a dip, and an IRAM hook
on every failed allocation (rule 44). Both ship, and print nothing personal.
On the RC8 soak the trap caught four dips, the lowest 2,700 B, and no
allocation failed. It also lost one capture: three dips came inside about
2 s and it had one slot, so it now keeps rings of eight.

A bench diagnostic then walked the heap block by block and named the
pieces: 12,800 B for each live network task's stack, 2 × 17,408 B of mbedTLS
record buffers for each TLS session, and a variable number of 2,432 B blocks.
Stacks and TLS records were about 70% of a deep drop. RC9 moved the six task
stacks to PSRAM and capped the network tasks at two alive at once. The route
fetch's footprint fell by 13 K, from a 68.2 K median to 55.2 K: the stack it
no longer held. And the
owner saw the whole screen wiggle on the cloud feed: map, cards and text. In
a blind A/B, RC9 wiggled in both of its cloud sessions and RC8 in neither,
although RC8 repainted more, and neither showed the zero-pixel stall that
`/api/stalls` can see. The only new traffic on the PSRAM bus was the stacks,
so by the rule written before the test they were reverted, not tuned
(rule 45). RC10 keeps the cap, the reaper that deletes finished tasks from
the loop, and TLS handshake and header deadlines on every fetch but the
local feeder's.

What was left is a cliff. Inside about one TLS session in 360, free memory
falls by 49-76 K for under 10 ms: on a 45-minute cloud diagnostic it went
from about 61 K to 1,340 B and was back above 46 K about 5 ms later. It is on
RC7, RC8 and RC10 alike. The block sizes named it: 2,432 B is a Wi-Fi
dynamic receive buffer with CSI on, one per received frame, up to 32 at once,
and one walked burst held 31 of them. Ordinary LAN multicast arrives in
bursts that fill them. RC11 initialises the Wi-Fi driver itself, before the
core does, with 24 buffers and CSI off, which makes each one 1,728 B, so the
pool tops out at about 44 K with its companions instead of about 80 K
(rule 46). On the bench overnight, 16 buffers dropped about 100 multicast
frames an hour; 24 dropped about 11, all of them harmless group traffic, and
never ran short of memory.

**What RC11 showed.** Before the soak, an owner-approved flood test on the
owner's own network sent mDNS multicast at 25 to 400 packets a second, alone,
beside up to eight idle TCP connections to the console, and the connections
alone. No step failed. Some were inconclusive only because no TLS session
happened to start in them, or because the flood's arrival could not be shown.
There was no reboot, no failed allocation and no Wi-Fi drop, the feeder kept
its 30 polls a minute, the lowest free memory was 34,692 B, and in the first
eleven steps not one of 2,622 pings to the gateway was lost. At 400 packets a
second the pool spent 977 ms at its limit in a step whose line was 1,000 ms. The idle connections could not hold buffers at all: the request
gate refused 6,901 of 6,901 with 414 at their first segment, which closes the
security review's R2-1. A slow-request variant of it, R2-1b, could not be
tested in the session and is below. The shake check, 20 minutes on the local
feed, logged 121 stalls over 40 ms, all of them LVGL repaints; none of the 32
still listed had flushed zero pixels, and the owner saw no shake. Then the soak: 28.5 hours on one boot, no reboot, no Wi-Fi
reconnect, no failed allocation, no heap dip and no shed fetch. The lowest
free memory was 25,988 B, against 2,700 B on RC8 and 744 B on RC7, and the
Wi-Fi pool dropped 18.8 frames an hour with nothing lost for want of memory.
The host suite ends at 585 tests and a second binary of 44, under ASan and
UBSan.

### Known limitations in v7.3.0

These are what a user of v7.3.0 can run into, and
the reviews asked for each to be named in the release notes:

- *adsb.lol can rate-limit the cloud fallback.* After about an hour of
  continuous fallback at the 8 s cadence it answered HTTP 429, and it was
  still refusing about five hours after the panel had stopped asking. The
  likely cause is adsb.lol's published limit: its API page says "no key: 500
  requests/day per IP" (<https://www.adsb.lol/docs/open-data/api/>, checked
  2026-11-28). At one request every 8 s (`AR_POLL_CLOUD_MS`) the panel makes
  500 requests in about 67 minutes, which matches when the 429s began. It
  was not measured on the panel: the firmware reads no quota header and no
  `Retry-After`, and none was recorded. The backoff handles it without harm,
  up to its 5-minute cap, but the cloud view goes dark until adsb.lol lets
  the panel back in. Planned for v7.4: a slower cloud cadence, and honouring
  `Retry-After`.
- *A local feeder that dribbles its response headers holds a network task.*
  The local feeder's plain-HTTP fetch is the one fetch without a header
  deadline, so a feeder (or a host on the LAN path to it) that sends its
  headers slowly enough keeps the feeder task, and 13,168 B of internal RAM,
  for good: the feed stops until a reboot. `/metrics` and the console
  report it after 5 minutes (`airradar_net_task_stuck_total`,
  `airradar_net_tasks_stuck`). Security review L-5, accepted at LOW for this
  release. The plan for v7.4 is a header deadline armed on each request over
  the reused socket, as the map tiles already have.
- *A slow request on the LAN might hold Wi-Fi receive buffers (R2-1b, LOW,
  not tested).* A client on your LAN that sends a valid request line and then
  dribbles the rest of its request head in many small segments might hold
  some of the Wi-Fi driver's receive buffers for as long as the console waits
  for that head. With enough of them it might pin the receive pool and slow
  the feeder until it stops sending. It needs access to your LAN, but no
  password. The form the security review first named, idle connections
  (R2-1), was tested and refused at the first segment (above); this variant
  was not tested for v7.3.0, and the owner chose to ship with it as a known
  limit. A test is planned for v7.4.
- *A multicast flood is tested only as far as it was run.* mDNS floods of up
  to 400 packets a second, beside eight idle console connections, cost the
  panel no service on one home access point. The results depend on the
  access point's multicast settings, so they hold for the network tested; a
  heavier flood, or a network configured differently, is untested.
- *Fetching a map range still shakes the screen while it is written.* After
  a first install or a location change, the four ranges are written one
  after another, about 80 s of shaking on the main screen. It is the one
  recurring flash write left (above).
- *The first update from v7.2.6 is the unprotected one.* Until the new image
  confirms itself, a reset brings back the previous one, and v7.2.6 accepts
  any image. Keep the panel powered until it has been on Wi-Fi for about
  15 s (two minutes if it cannot join); if it comes back on v7.2.6, upload
  v7.3.0 again.
- *The TLS-session heap cliff is capped, not shown gone.* The Wi-Fi pool
  bound caps its likeliest cause, but the check on the cloud feed, where the
  cliff was measured, could not run because adsb.lol was refusing the panel.
  No allocation failed in any soak, and the low point is reported rather than
  guaranteed. The 30,000 B floor waits for v7.4.

**Accepted, or still open.** None of these blocks the release, and each is
written down so it is a decision rather than a surprise:

- An authenticated `/update` still holds the loop while it uploads, so the
  panel pauses, but no longer through the stock parser: a stalled or malformed
  upload ends within 5 s of its last byte and 2 minutes overall (R3-S7).
- A client that stops reading a large response can hold a write for about
  10 s.
- Four connections can fill the console's slots.
- A request head longer than one TCP segment is refused.
- HTTPClient's header phase has a deadline on every fetch now except the
  local feeder's (above).
- A route that adsbdb answered with 404 is not asked again until the next
  reboot, now that the route table lives in RAM.
- While the Wi-Fi screen is open, the panel does not rejoin on its own.
- A corrupted cache partition stays unmounted until it is erased by hand.
- Without a password the read-only console stays open, but it no longer
  gives away home: no home lat/lon and no `/screen.bmp` (R2-S6), and since
  round 3 no traffic list either, only counts, and no `/api/select` (R3-S3).
  The feeder URL needs a password too (R2-S4). All of it is stated in
  [`WEB_CONSOLE.md`](WEB_CONSOLE.md).
- Airline names lose accented letters, which the panel's fonts could never
  draw anyway.
- The history rewrite ran on 2026-11-28. It removed real captures and
  personal values from old commits, and every commit id from before that date
  changed. A copy cloned before then still holds the old commits, and a
  rewrite cannot recall it.
