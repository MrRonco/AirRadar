<div align="center">

# AirRadar

**A real-time ADS-B air-traffic radar that runs entirely on an ESP32-S3 touchscreen.**

No cloud account. No API key for the aircraft data. No companion app. Point it at your
own receiver and it draws the sky above your house on a 7-inch panel.

[![firmware](https://img.shields.io/badge/firmware-v7.3.0-6fc7d8?style=flat-square)](docs/HISTORY.md) [![platform](https://img.shields.io/badge/ESP32--S3-16MB%20%2F%208MB%20PSRAM-9b8ce0?style=flat-square)](docs/HARDWARE.md) [![ui](https://img.shields.io/badge/LVGL-8.3.11-ffc061?style=flat-square)](https://lvgl.io) [![data](https://img.shields.io/badge/aircraft%20data-no%20API%20key-6fc7d8?style=flat-square)](#data-sources) [![install](https://img.shields.io/badge/install-one--click%20web%20flasher-9b8ce0?style=flat-square)](https://mrronco.github.io/AirRadar/flasher/) [![license](https://img.shields.io/badge/license-GPL--3.0--or--later-ffc061?style=flat-square)](LICENSE) [![coffee](https://img.shields.io/badge/buy%20me%20a%20coffee-mrronco-9b8ce0?style=flat-square&logo=buymeacoffee&logoColor=white)](https://www.buymeacoffee.com/mrronco)

<img src="docs/img/panel.png" width="820" alt="AirRadar main screen: a dark base map under a coverage disc ringed by a graduated bearing bezel, twenty aircraft around London Heathrow with their callsigns, low arrivals in amber clustered near the centre, a coasting callsign prefixed with a tilde, a full hour of traffic history as a sparkline in the left card, and a Qantas 787-9 pinned in the right-hand card with its Perth to London route and a live instrument grid">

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

</div>

---

## What it does

AirRadar turns a Waveshare 7-inch ESP32-S3 touch panel into a standalone radar scope.
It polls **your own ADS-B receiver** every two seconds, dead-reckons every target between
polls so the picture stays smooth, and enriches what it sees from a handful of keyless
public APIs — airline, route, airframe, weather.

It is a finished appliance, not a demo sketch. Provisioning, network config, OTA
updates, a web console, Home Assistant integration and persistent caches all live on
the device. The only things you supply are Wi-Fi, coordinates and a Web & API password.

| | |
|---|---|
| **Feeder-first** | Reads `aircraft.json` from any readsb/tar1090 feeder (adsb.im, PiAware, dump1090-fa) at 2 s. Falls back to adsb.lol when the feeder cannot be reached, and snaps back on its own. |
| **It never stops moving** | Targets are dead-reckoned from heading and ground speed between polls. Lose a report and the glyph goes translucent and *coasts* along its last vector before dropping at 60 s. |
| **Reads at a glance** | Glyph colour encodes altitude band, glyph size encodes proximity, a white ring marks selection, a square marks military, `[brackets]` mark your watchlist. **Red is reserved for emergency squawks** — 7500, 7600, 7700 — and nothing else uses it. |
| **Real base map** | Esri World Dark Gray Base tiles, keyless, stitched on-device into one 800×480 image behind the whole screen, dimmed outside your coverage radius so the disc still reads as the instrument. See [Data sources](#data-sources). |
| **Knows the flight** | Airline logo and name, origin → destination, airframe type, registration and year — resolved lazily and cached in RAM, so each is fetched once per boot. |
| **Says what is coming toward you** | `NEAREST` is not just a distance. Closing traffic reads `9 KM IN 3 MIN`; anything on its way out reads `OUTBOUND`. Computed from data already on the wire — no network, no extra fetch. |
| **Remembers the last hour** | A sparkline of aircraft-in-range per minute, so "is this busy or quiet?" has an answer. 60 bytes of RAM, repainted once a minute, nothing written to flash. |
| **Says when it does not know** | Coasted positions are marked, a departed pin stops reporting `LIVE`, an unsynced clock says `SYNCING` rather than a plausible time, and a capped track list says `OF 57`. |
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
password is set. Before the password is checked, every request has to pass three
guards in order: the `Host` header must be a name this device answers to (its mDNS
name, the bare label or its IP); `Sec-Fetch-Site` must not say `cross-site` or
`same-site`, except for a plain link that opens the console; and `Origin`, when
present, must match that Host exactly. An origin check alone proves only that a
requester agrees with itself, which under DNS rebinding it always does.

**Set a password.** A new device has none. Until one is set:

- `/update`, `/forget`, `/wifi`, `/net`, `/integrations` and `/api/probe` answer
  **403** with an explanation, before anything is changed;
- `POST /api/config` refuses the fields that change where the device connects or who
  can log in: `ppass`, `ssid`, `pass`, the static-IP fields (`nstat`, `nip`, `ngw`,
  `nmask`, `ndns`), `mqtturi`, `mqtten` and the feeder URL `feed`;
- `/save` refuses a change of feeder URL (the console shows it read-only), because
  it makes the device fetch whatever URL it names, every few seconds. The touchscreen
  can still change it;
- the panel shows a banner above the scope, **WEB CONSOLE OPEN · SETTINGS › NETWORK**,
  which goes away as soon as a password is set.

**The first password can only be set on the touchscreen** (Settings → NETWORK → Web
password). No web route can set it while it is empty, because otherwise whoever
reached the console first could set one and lock you out. After that it can also be
changed from the console. It must be **8–64 printable ASCII characters**. A shorter
password set before v7.3.0 keeps working; it just cannot be set again.

Without a password, the read-only routes and `/save` (location, labels, units and
clock) stay open on your LAN, but they do not give away where the panel is.
`/api/state` and `/api/config` leave out the home `lat`/`lon`, and the console's
location fields are blank (left blank, they keep the stored values). **The traffic
list is hidden too**: aircraft in range, with their positions, would put home inside
the radar's range circle. `/api/state` carries the counts (`in_range`, `heard`,
`coasting`, `in_range_total`) with `traffic_hidden: true` and a note in place of the
`flights`, `nearest` and `selected` fields, the console's traffic table shows that
note, and `/api/select`, which would confirm whether a given aircraft is in range,
answers 403. `/screen.bmp`, which shows the map around home, answers 403 as well,
and `/api/stalls` leaves out its list of recent repaints.
Once a password is set, whoever supplies it gets everything at full precision.
MQTT is not affected.

**What stays visible without a password,** because the console and Home Assistant
need it: the aircraft counts (in `/api/state` and `/metrics`), the weather at home
(temperature, wind and conditions), the radar's range, the time zone, the source
name and the device's own diagnostics. None of these is a position, but they are not
nothing either. The time zone names a region. A very patient client could record the
in-range count over days and match its steps against public flight tracks, or match
the weather against a public forecast grid, and narrow your location to roughly a
weather-model cell. If that matters to you, set a password: then every route needs it.

**Unauthenticated settings changes are spaced out.** Without a password, `/save` and
`POST /api/config` accept a change at most every 3 s, and a change of home position
(which refetches the map and writes it to flash) at most once a minute; sooner answers
**429** with `Retry-After`. The limit is for the whole device, not per address, so
anyone on your LAN who keeps changing settings delays your own changes too; a
`POST /api/config` that names no setting is answered without counting. With a
password there is no limit.

**Failed logins back off.** The first 5 wrong passwords from one address are free. The
sixth still gets 401, and from then on the console answers **429** with `Retry-After`,
even to the right password, until the lockout ends. The lockout starts at 30 s, doubles
with each further failure up to 15 min, and is forgotten after a success or 15 min of
quiet. The same wrong password sent again counts once, so a console tab left open after
a password change cannot lock its own machine out. The touchscreen is never locked out.

**Requests are bounded,** so a slow or oversized request cannot hold up the display.
The request line is at most 1,024 bytes, the head at most 1,436 bytes (one TCP
segment) with up to 32 headers, and a body at most 4 KB (except `/update`). Chunked
encoding is not accepted, and a request has 2 s to arrive. A body sent anywhere but
`/update` must be `application/x-www-form-urlencoded`, `application/json`,
`text/plain` or untyped; anything else, `multipart/*` included, gets 415. A head
with a bare CR or LF, or any control byte other than tab, gets 400. `/update` takes only a `POST` with a `Content-Length` and a
`multipart/form-data` boundary, and its body may pause at most 5 s and take at most
2 minutes in all. Anything else is refused with 400, 405, 408, 411, 413, 414, 415, 431
or 501. Responses are bounded the same way: a client
that reads slowly or not at all gets 1.5 s to take the whole response, and is then
cut off. `/screen.bmp` (1.15 MB) gets 10 s.

**Every response** carries `X-Frame-Options: DENY`, `X-Content-Type-Options: nosniff`
and `Referrer-Policy: no-referrer`. The console page also carries a
`Content-Security-Policy` with a fresh nonce on each load, and every value it shows
from the feed or the route lookup is escaped.

### API

| Endpoint | Purpose |
|---|---|
| `GET /api/state` | Device state and counts as JSON, plus the full track list (`flights`, `nearest`, `selected`) once a password is set |
| `GET` / `POST /api/config` | Read or write every setting. Booleans must be `1`/`0`/`true`/`false`/`on`/`off`; anything else is a 400. Secrets are never served: `mqtturi` and `feed` come back without their `user:pass`, and posting that redacted value back keeps the stored credentials |
| `GET /metrics` | Prometheus format, including `heap_free` / `heap_min` / `heap_largest` and the series below |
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

New in v7.3.0, `/metrics` also says **why** something is missing:

| Series | Reads |
|---|---|
| `airradar_map_status{reason="..."}` | `ok`, `none`, `provider_placeholder`, `identical_tiles`, `tile_fetch_failed`, `tile_decode_failed`, `no_memory` or `tls_busy` — a blank map explained without a serial cable |
| `airradar_fs_ok{state="..."}` | `1` while the cache partition is usable; `0` with `unmountable`, `format_failed` or `no_partition` means no map cache this boot (see `firmware/BUILD.md` for the manual erase) |
| `airradar_feed_parse_failures` | Local feeder bodies that arrived but could not be used. Rising while `airradar_feed_local` stays 1 means "feed too large or malformed", not "feeder down" |
| `airradar_feed_last_parse_error{reason="..."}` | `ok`, `no_aircraft_array`, `truncated`, `bad_element`, `element_too_big`, `bad_separator` or `no_memory` (the device's own allocation failed). While the latest poll has such a body, the panel's Overview status row reads `FEED · <reason>` in amber instead of `STALE` |
| `airradar_cloud_failures_total` | Cloud fallback attempts that failed since boot. Rising means the local feeder is not reachable and the cloud is not answering usably either; attempts are backed off from 8 s to 5 min. A cloud body that does not parse counts here, not in `airradar_feed_parse_failures` |
| `airradar_cloud_last_failure{reason="..."}` | `none`, `transport` (DNS, connect, TLS or a timeout, including the header deadline), `http_status` (anything but 200), `framing_refused` (a 200 whose framing is not read), `body_framing`, `body_budget` (the body's deadline or byte cap) or `parse` |
| `airradar_dns_cache_clears_total` | Clears of the DNS cache by the Wi-Fi core's name lookup, each made under lwIP's core lock. Every boot makes at least one at its first hostname fetch, so 0 after the map or weather has loaded means the firmware was built from a stale build folder (see `firmware/BUILD.md`) |
| `airradar_dns_cache_clears_pending_total` | Of those, the clears that ran while another lookup was still waiting: an indicator of the condition that rebooted an early v7.3.0 release candidate on a Wi-Fi rejoin |
| `airradar_dns_redirect_missing` | `1` once weather has arrived with no DNS cache clear ever counted: the firmware was built from a stale build folder and can reboot on a Wi-Fi rejoin. Rebuild it as `firmware/BUILD.md` says. Stays `0` with weather off |
| `airradar_wifi_disconnects_total` | Wi-Fi station disconnects since boot, each also printed on the serial console as `[net] disconnected (reason N NAME)`. Every failed reconnect attempt counts, so an outage of a few minutes adds several |
| `airradar_wifi_last_disconnect_reason` | The last disconnect's reason code, as ESP-IDF numbers them (`wifi_err_reason_t`: 200 `BEACON_TIMEOUT`, 201 `NO_AP_FOUND`, 202 `AUTH_FAIL`, ...); `0` means none since boot |
| `airradar_wifi_rejoin_attempts_total` | Times the panel itself rejoined the stored network because the Wi-Fi core had not reconnected (30 s after the drop, then at most every 3 min; an association that has had no address for 3 min is dropped and retried too). Rising while the panel stays offline means the network is not answering, not that the panel has given up |
| `airradar_wifi_rx_bound` | `1` while the Wi-Fi driver's receive pool is bounded as the firmware set it at boot: 24 dynamic receive buffers of 1,600 B, read from the driver itself on every scrape; `0` otherwise, with the reason in `airradar_wifi_rx_state` |
| `airradar_wifi_rx_state` | Why `airradar_wifi_rx_bound` reads what it does: one series per `state`, always all six, `1` on the current one and `0` on the rest. `bound` (in force), `dyn` (a different buffer count, for example the core's 32 after a Wi-Fi re-initialisation), `csi` or `len` (frames still sized for channel-state capture, 2,212 B), `layout` (the driver does not look like the one the firmware was built against) or `unread` (nothing could be read, which includes a failed initialisation at boot) |
| `airradar_wifi_rx_init_error` | The result of the firmware's own Wi-Fi initialisation at boot, as an ESP-IDF error code; `0` means it succeeded. Anything else means the core initialised Wi-Fi its usual way, unbounded, and `airradar_wifi_rx_bound` reads `0` |
| `airradar_wifi_rx_buffers_limit` | The receive pool's buffer limit as the driver holds it now (24 when bounded, 32 from the core's own init, 0 when unread) |
| `airradar_wifi_rx_buffers_peak` | The most receive buffers in use at once since boot, sampled every millisecond. Reaching the limit in a burst of network chatter is the bound working |
| `airradar_wifi_rx_at_limit_ms_total` | About how many milliseconds since boot the pool had every buffer in use: about 15 ms in four hours on the bench, and up to 1 s an hour is normal |
| `airradar_wifi_rx_full_total` | Received frames the driver dropped because every buffer was in use. Bursts of network chatter (mostly multicast) cause a few: about 11 an hour on the bench overnight, and up to 100 in an hour is normal. Rising steadily, beside slow or failing fetches, means the pool is too small for this network or something on it is flooding it |
| `airradar_wifi_rx_nomem_total` | Received frames the driver dropped because internal RAM was exhausted. It must stay `0`: any rise means the device ran out of memory while receiving |
| `airradar_heap_dips_total` | Times free internal RAM fell below 16 KB (one per episode; it re-arms at 20 KB). Each episode also prints `[heap] dip #N ...` lines on the serial console: the heap's block counts, what was in flight, the TLS holder and how long it had held, the last 2 s of free, the recent task and TLS events, the task list and the web route |
| `airradar_heap_dip_low_bytes` | The lowest free internal RAM the 1 ms sampler saw in the current or last dip; `0` before the first |
| `airradar_alloc_failed_total` | Internal or external allocations that failed since boot, each also printed as `[heap] alloc failed: <size> B caps 0x.. in <task>` |
| `airradar_alloc_failed_last_size` | The size of the last failed allocation, in bytes |
| `airradar_heaptrap_overflow_total` | Everything the trap lost: failed-allocation records that found the queue full, dip snapshots, episode ends and TLS-session records that found their queue full (eight captures, eight episode ends and four session records can wait to be printed, and the first capture of each of four dips in a row always has a slot), and **print drops** (console lines discarded after the console refused them for 2 s, for example a terminal attached but paused). Should stay 0. It does not count skipped deeper captures, which are the next metric |
| `airradar_heaptrap_deeper_skipped_total` | Extra captures of a dip that was already captured once, as it fell 4 KB and 8 KB lower, that were skipped because every free slot was held for the first capture of the next dips; the dip's `[heap] dip #N over` line says `N deeper captures skipped`. Not a loss of the dip itself, and not part of the overflow count; non-zero only in a cluster of dips |
| `airradar_heap_sampler_min_bytes` | The lowest free internal RAM the trap's 1 ms sampler has seen since boot. Beside `airradar_heap_min` (the allocator's own minimum): when that is far lower, the dip was too short for the sampler |
| `airradar_heap_unseen_lows_total` | New lows of `airradar_heap_min` under 16 KB that the sampler never saw as a dip: dips shorter than 1 ms |
| `airradar_tls_session_low_bytes` | The lowest free internal RAM seen during any one TLS session since boot |
| `airradar_tls_low_sessions_total` | TLS sessions during which free internal RAM fell under 20 KB; each also prints `[heap] tls session` on the console |
| `airradar_net_tasks_started_total` | Network tasks started since boot (feeder, routes, weather, ISS, logos, map). Always equals `airradar_net_tasks_reaped_total` plus `airradar_net_tasks_alive` |
| `airradar_net_spawn_deferred_total` | Network fetches that had to wait for their turn at least once. A fetch waits while the feeder and one other network task are running, while a finished task is still waiting to be cleaned up, or behind an older waiting fetch. Each wait counts once, however long it lasts. A fetch whose turn comes but which the low-memory TLS gate then holds back starts a new wait, so this is an upper bound on held fetches. Routes, weather, the ISS, logos and the map take turns, oldest first. A fetch that stops asking gives up its place after 3 seconds |
| `airradar_net_task_stuck_total` | Network tasks still unfinished 5 minutes after they started (6 minutes 5 seconds for the map). Each also prints `[net] ... not reaped, slot released` on the console. Such a task is never deleted, but it stops blocking the other kinds. Should stay 0 |
| `airradar_net_tasks_reaped_total` | Finished network tasks deleted by the main loop |
| `airradar_net_tasks_stuck` | Network tasks unfinished past that limit right now. Should be 0 |
| `airradar_net_tasks_alive` | Network tasks that exist right now, running or finished and not yet cleaned up: 0-2, or 3 while a stuck task is reported |
| `airradar_net_spawn_heap_shut_total` | Stretches of low internal memory seen by a fetch decision: a route, weather, ISS, logo or map fetch was due, and starting its task would have left too little memory for it, so it waited. Counted once when a stretch begins, however many fetches it held back, and once more for every 5 seconds or longer that a refusal follows the last one, so a shortage that lasts keeps counting. A stretch ends at the first check that finds enough memory 5 seconds or more after the last refusal. These fetches never reach `airradar_tls_shed`. On the local feed usually 0 or a small number; on the cloud feed it can count steadily, because an ISS poll can fall inside a cloud feed's TLS session |
| `airradar_net_spawn_heap_shut` | 1 if the latest of those checks refused, 0 if it passed. It should read 0 when the panel is idle; a 1 that stays means fetches are being held back right now |
| `airradar_net_spawn_failed_total` | Network tasks that could not be started because internal memory had no room for the task. The fetch is skipped and tried again later. Should stay 0 |
| `airradar_tracks_evicted` | Stale tracks displaced by a nearer new aircraft when the 40-track table is full |
| `airradar_tracks_dropped` | New aircraft that found no slot at all. Should stay 0 |

The reason labels are fixed firmware tokens, never upstream text.

`curl -u admin` asks for the password at a prompt, so it never sits in your shell
history:

```bash
curl -s -u admin http://airradar.local/api/state | jq '.flights[0]'
curl -u admin --data-urlencode url=http://<your-pi>:8080/data/aircraft.json \
     http://airradar.local/api/probe
curl -u admin -F "update=@airradar-ota.bin" http://airradar.local/update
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
the usual way. Every update after that must be signed.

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
| [adsbdb](https://www.adsbdb.com) | Airline name, origin → destination | Lazy, cached in RAM for the boot |
| [Open-Meteo](https://open-meteo.com) | Local conditions and wind | ~15 min |
| [Esri World Dark Gray Base](https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer) | Dark base map tiles, keyless. Credit: Esri, HERE, Garmin, © OpenStreetMap contributors, and the GIS user community (the layer's own copyright text). The panel shows "Esri · (c) OpenStreetMap" under the scope and the whole text in Settings › System › About; the web console footer shows the whole text | Once per {lat, lon, range}, cached to flash |
| [esp32flight-logos](https://github.com/theqkash/esp32flight-logos) | Airline logos — *optional layer, no licence granted*; fetched from a pinned commit | On demand, cached in RAM for the boot |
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
location change, is the one flash writer left.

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
