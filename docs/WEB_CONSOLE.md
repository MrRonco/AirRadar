# The web console and API: reference

The console and its API: who can reach what, every endpoint, the Home
Assistant integration, how requests are bounded, and what each `/metrics`
series reads. The README's [web console](../README.md#the-web-console)
section is the short version.

Everything here describes the v7 firmware under `firmware/AirRadar/`. The
legacy v6 sketch at the repo root has none of it (see
[Repo layout](ARCHITECTURE.md#repo-layout)).

Open `http://airradar.local/` from anything on the network. It is laid out for a
desktop on a 1240 px grid and reflows down to a phone, which matters mostly because
the one time you need the console urgently is the one time you are not at your desk.

<div align="center">

<img src="img/web-console.png" width="880" alt="The AirRadar web console: a status strip of five live tiles above an open diagnostics group, a traffic table with a squawk column scrolling inside a box the same height as the panel mirror beside it, and configuration forms for radar, network and integrations">

<sub>The console's own HTML, built from the firmware source and served locally with synthetic
traffic at the demo location; the panel mirror shows the harness's render of the main screen. The two headline tiles are <b>IN RANGE</b> and <b>COASTING</b>, which measure the same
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

## Access and the Web & API password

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
  address settings, the feeder URL and diagnostics stay visible, and the paragraphs below say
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

The full model follows, with the guards in order, every refused field, the rate
limits, the request bounds and the response headers.

**The guards, in order.** Before the password is checked, every request has to pass three
guards in order: the `Host` header must be a name this device answers to (its mDNS
name, the bare label or its IP); `Sec-Fetch-Site` must not say `cross-site` or
`same-site`, except for a plain link that opens the console; and `Origin`, when
present, must match that Host exactly. An origin check alone proves only that a
requester agrees with itself, which under DNS rebinding it always does.

**The console is plain HTTP.** The device's web server has no TLS, so every request
and response crosses your network readable by anyone who can watch it: Basic auth is
an encoding, not encryption, and the `admin` password travels with every request,
just as home position and traffic travel in the responses once you are logged in.
Use the console only on a network you trust, and do not reuse the password anywhere
else. Someone who captures it can do whatever the console can: read the home
position, the traffic list and `/screen.bmp`, change any setting, Wi-Fi and network
included, and upload to `/update`. What it does not give them: `/update` still
installs only images signed with the release key, so a captured password cannot put
unsigned firmware on the panel; the stored Wi-Fi password and the `user:pass` of the
feeder and MQTT URLs are never served back; and the touchscreen is never locked, so
you can always set a new password there. MQTT is plain too (see
[Home Assistant](#home-assistant)).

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
name and the device's own diagnostics. `GET /api/config` and the console page also
show the Wi-Fi network name (SSID), the static-address settings, the feeder URL and
the MQTT broker address (both URLs without their `user:pass`), so that the forms can
show what is stored. None of these is a position, but they are not nothing either.
The time zone names a region, and an SSID can be looked up in public Wi-Fi location
databases. A very patient client could record the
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

## Endpoints

| Endpoint | Purpose |
|---|---|
| `GET /api/state` | Device state and counts as JSON, plus the full track list (`flights`, `nearest`, `selected`) once a password is set |
| `GET` / `POST /api/config` | Read or write every setting. Booleans must be `1`/`0`/`true`/`false`/`on`/`off`; anything else is a 400. Secrets are never served: `mqtturi` and `feed` come back without their `user:pass`, and posting that redacted value back keeps the stored credentials |
| `GET /metrics` | Prometheus format, including `heap_free` / `heap_min` / `heap_largest` and the [series listed below](#metrics) |
| `GET /screen.bmp` | The live 800×480 framebuffer as a BMP. Needs a password: it shows the map around home |
| `POST /api/select` | Pin an aircraft on the panel by ICAO hex. Needs a password, like the track list |
| `POST /api/probe` | Device-side fetch test — settles "is it my firewall or your firmware?" POST only; a GET answers 405 |
| `GET /api/stalls` | Per-stage loop timing; with a password, also the recent events with their flushed pixels and bounding box |
| `GET /api/heapwalk` | Live heap blocks *with their contents*. **Bench builds only**: compiled in only when `AR_DIAG` is defined, never in a release |
| `POST /update` | Signed OTA firmware upload (see [Updating](INSTALL.md#updating-an-installed-device)) |

`/api/probe`, `/api/stalls` and `/api/heapwalk` are diagnostics rather than API surface, and they are in this table
because each one closed an investigation that inspection had failed to close. On this
board CDC-on-boot makes serial awkward, so the device reports on itself over HTTP.
`/api/heapwalk` is the exception: heap contents can include anything the device holds,
passwords included, so release builds leave it out.

Every `/metrics` series added in v7.3.0, for the map, the cache, the feed, the cloud,
DNS, Wi-Fi, the heap trap and the network tasks, is listed with what it reads
**[below](#metrics)**. Each one that says *why*
uses fixed firmware tokens, never upstream text.

`curl -u admin` asks for the password at a prompt, so it never sits in your shell
history:

```bash
curl -s -u admin http://airradar.local/api/state | jq '.flights[0]'
curl -u admin --data-urlencode url=http://<your-pi>:8080/data/aircraft.json \
     http://airradar.local/api/probe
curl -u admin -F "update=@airradar-ota.bin" http://airradar.local/update
```

## Home Assistant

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

## `/metrics`

`GET /metrics` is Prometheus text. Besides `heap_free`, `heap_min` and
`heap_largest`, it carries the series below, new in v7.3.0, which say **why**
something is missing:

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
