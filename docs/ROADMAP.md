# Roadmap

What comes next, what is parked, what is genuinely unsolved, what the v7.3.0
review left open and, last, what has shipped. The version-by-version
narrative lives in [`HISTORY.md`](HISTORY.md); this file is the
forward-looking part, and its "Shipped" section is a summary of that
narrative.

## Next: v7.4, the platform release

The immediate roadmap after v7.3.0. Not a rewrite: the architecture holds, and
most of CLAUDE.md's rules describe the hardware, so a rewrite would meet every
one of them again and reset five security-review rounds to zero. What hurts is
the platform under the code and the files that grew past the 800-line cap
(at v7.3.0: `svc/web.cpp` 1,873 lines, `ui/ui_cards.cpp` 1,654,
`config.h` 912, `ui/ui_scope.cpp` 880 and `net/maptiles.cpp` 804, counted
with `wc -l`), and each item below replaces one of them behind the seam it
already has. One
item per step, gates green between steps.

1. **Own the ESP-IDF configuration.** The arduino-esp32 core ships its IDF
   libraries prebuilt, so nothing in `sdkconfig` can change, and that is why
   the flash-write shake cannot be cured today (Known-unsolved, below). Move to
   custom-built libraries or Arduino as an ESP-IDF component: every Arduino API
   stays, the configuration becomes ours. The build path, its CI and release
   implications and the panel measurement are being established in a spike
   before this is committed to.
2. **Display driver, if item 1 is not enough.** LovyanGFX's `Panel_RGB` feeds
   the panel by GDMA straight from PSRAM. If the spike shows that path cannot
   survive a flash operation, move the panel to ESP-IDF's `esp_lcd` RGB driver
   with bounce buffers, the documented arrangement. Only `hal/` and `flush_cb`
   change; rules 3, 9 and 10 are re-measured, not assumed.
3. **The web console out of C++.** `svc/web.cpp` is 1,873 lines and builds the
   console's HTML as strings. Move the HTML, CSS and JS to static files, embedded
   gzipped in flash and served beside the JSON API; split routing, auth, API and
   console. Then weigh `esp_http_server` against the stock `WebServer`, whose
   behaviour the request gate and multipart parser were written to work around.
   Every route keeps its security review findings as regression tests.
4. **Split `ui_cards.cpp` and shorten `loop()`.** Half of this item shipped
   in v7.3.0: the settings tabs split `ui_settings.cpp` (1,150 lines) into
   `ui_set_*.cpp` and the editors, and it is now 154, with `settingsBuild` at
   20. What is left is `ui_cards.cpp` (1,654 lines), whose `updateOverview`
   is 190, and `loop()` in `AirRadar.ino`, 164 (both measured at v7.3.0 from
   the opening line to the closing brace). Sequencing decisions move into
   `logic/` with tests, as the v7.3.0 first-run flow did.
5. **Retire Arduino `String` on the device side** for fixed buffers as each
   file is touched. At v7.3.0 the word occurs 129 times in the firmware
   sources outside `logic/`, `assets/` and `third_party/` (`grep -ow`; the
   71 written here at v7.2.6 cannot be reproduced by that count or any
   similar one, so treat 129 as the baseline). It fragments the internal heap
   that the TLS gate has to defend.
6. **Fewer shared globals.** `core/state.h` declares 40 (`extern` lines,
   unchanged at v7.3.0), guarded by convention
   (`volatile` flags, `g_dataMux`). Rules 17 and 18 both came from that
   pattern. Narrow each task's handoff to one typed struct per task where the
   item above touches it.

Also for v7.4, outside the platform work. These came out of the review of
the public repository on 2026-11-28:

- **The cloud fallback goes dark after about an hour, and adsb.lol's quota
  is the likely cause.** Its API page says "no key: 500 requests/day per IP"
  (<https://www.adsb.lol/docs/open-data/api/>, checked 2026-11-28). At one
  request every 8 s (`AR_POLL_CLOUD_MS`) the panel makes 500 requests in
  about 67 minutes, which is consistent with when adsb.lol began to answer
  HTTP 429 (the first of the
  [known limitations](HISTORY.md#known-limitations-in-v730), and the
  deviation for item 34 (i) in the [HIL record](hil/v7.3.0.md)). It was not
  measured on the panel: the firmware reads no quota header and no
  `Retry-After`, and none was recorded. v7.4: a cloud cadence that fits the
  quota, honouring `Retry-After`, and an optional key that the device owner
  enters.
- **The weather is shown without Open-Meteo's credit.** Open-Meteo's API
  data is under CC BY 4.0, and its licence page asks for a credit and a link
  "next to any location Open-Meteo data are displayed"
  (<https://open-meteo.com/en/licence>, checked 2026-11-28). The README
  credits it. The console footer and the panel, where the weather is shown,
  do not. v7.4: the credit beside the weather on the console and on the
  panel, as static text from `config.h` with a host test, the way the
  adsb.lol credit is done.
- **The weather query gives the home position to about 11 m.** Every 15
  minutes it sends the latitude and longitude to four decimals
  (`net/enrich.cpp`). v7.4: round the query to two decimals, about 1 km.
- **A release cannot be rebuilt and compared, and an image does not name
  its commit.** The v7.3.0 image holds a build date and time (the strings
  `Nov 25 2026` and `08:16:09`; they come from the core or a library, since
  the firmware's own sources use no `__DATE__`), so a second build of the
  same commit would not give the same bytes. That follows from the stamp; it
  was not tested by building twice. Neither the image nor `/metrics` carries
  the commit id. v7.4: the commit id in the image and on `/metrics`, and no
  build timestamp. The rest of release provenance is under "Open from the
  v7.3.0 review", below.
- **Neither the panel nor the console says what licence the firmware is
  under.** Settings › System › About and the console footer carry the
  version, the repository and the map credit, but no licence and no warranty
  line. v7.4: one line in each, the licence (GPL-3.0-or-later) and "no
  warranty". The console footer is web-console code, so the change takes a
  security review (CLAUDE.md, "Testing and review", item 4), and a new About
  row has to fit its page (CLAUDE.md, "Settings").
- **The notices for the platform libraries are kept by hand.**
  `THIRD-PARTY-NOTICES.md` is written by hand, while what is linked into the
  images (lwIP, wpa_supplicant and TLSF among them) comes from the core's
  prebuilt libraries and can change with a core upgrade. v7.4: generate the
  notices for the linked platform libraries from the build.

## Still parked

- **Aircraft type silhouettes** on the Selected card — the conventional
  avionics answer, self-drawn so no licensing entanglement, keyed off `t`.
- **Dusk dimming** — the backlight is on/off only, so this means scaling the
  palette by local time rather than the backlight. Night mode blanks, now with
  tap-to-wake and an emergency override.
- **Trails**, **a web `/live` page**, **ETA to destination**.
- **Session stats beyond the hour** — max range today, peak count. The v7.2.5
  sparkline holds 60 minutes in RAM and deliberately writes nothing to flash;
  anything longer has to answer CLAUDE.md rule 22 first.
- **Aircraft photos** — blocked on licensing, not code. See
  [`V7_PORT.md`](V7_PORT.md).
- **A key-based base-map provider.** Esri has announced the retirement of the
  World Dark Gray Base layer for December 2029. Its successor needs a key, which
  means a key stored in NVS and entered on the panel or the console. The
  provider is one block of `config.h` (`logic/tile_provider.h`), so the code
  side is a swap plus an `AR_MAP_RECIPE` bump.
- **Zoom+1 base-map detail.** Fetching one zoom level deeper than
  `chooseZoom()` picks today gives a sharper ground. It costs 4x the tiles, so
  TLS time and the mosaic's PSRAM grow with it, and Esri's stand-in starts at
  z11-z12 over deep ocean, where it would then be reached.

## Known-unsolved

- **A flash write will always shake this panel.** Flash and PSRAM share the
  MSPI bus and `CONFIG_SPI_FLASH_AUTO_SUSPEND` is not set in the prebuilt
  arduino-esp32 libraries. Write frequency is mitigation; the cure needs a core
  rebuild, which costs the "one `arduino-cli compile` away" property the
  project is built on. Same wall as standalone heap tracing. The owner has
  accepted that cost: it is v7.4 item 1 (and item 2 if the driver needs it).
- **Time zones are a curated table, not tzdata**, so a DST-rule change needs a
  firmware update.
- **The OTA release key is a single point of failure.** If it is lost, every
  v7.3.0+ device can only be updated over USB. The only mitigation is an
  offline backup, which is the owner's job.

## Solved since this list was first written

Both of the original entries here are closed, and the reasons are worth keeping:

- ~~**Internal heap drain, ~72 B/s.**~~ Solved in v7.2. It was `vTaskDelete(NULL)`
  skipping a `DynamicJsonDocument`'s destructor in `issTask`. This file
  previously stated the drain "tracks feeder poll count" — that was read off a
  counter which was never incremented, and it is exactly the kind of confident
  wrong attribution the rest of these documents exist to prevent.
- ~~**The settings screen never had the geometry pass the main screen got.**~~
  Done across v7.2.4 and v7.2.5: 44 px rows, outlined chips, visible
  scrollbars, a list-based time zone picker and a metric/imperial switch.

## Open from the v7.3.0 review

Decisions and residues the release ships with. Each is known and written
down; none blocks the release. The finding ids cited here (R2-C1, L-5, S-S2
and the rest) are listed with their severity and status in
[`security/v7.3.0-review.md`](security/v7.3.0-review.md); the review reports
themselves are not published.

- **Base map source — resolved in v7.3.0.** CARTO's raster basemaps now need an
  API key (keyless requests get one "API KEY REQUIRED" tile). The owner chose
  **Esri World Dark Gray Base**, keyless, with a provider tone remap, decoded
  by a vendored and patched TJpgDec. A map cached by an earlier version is
  not shown: the first Esri fetch of each range overwrites it in place, and
  nothing is written at upgrade (R2-C1). `firmware/tools/tintpreview.py`
  previews it. The scope carries "Esri · (c) OpenStreetMap"; the About card
  and the web console carry the layer's whole credit.
- **Cloud aircraft source — resolved in v7.3.0.** airplanes.live began
  answering every keyless request with 403 ("Please contact us"), so the
  fallback heard nothing, on v7.2.6 as well. The owner chose **adsb.lol**:
  the same readsb `/v2/point` query and `ac` reply, keyless, its data under
  ODbL 1.0. The position is still sent to 4 decimals (owner decision). The
  provider is the one constant `AR_CLOUD_API`, and adsb.lol offers keys on
  request, so a future key requirement means an NVS-stored key, like the map.
- **Done in v7.3.0 RC9: a header-phase deadline for the other fetches.**
  Rule 41's round-2 review found that HTTPClient reads a response's status
  line and headers with no total deadline and no line bound
  (`handleHeaderResponse`, HTTPClient.cpp:1181-1294). The cloud request got
  `net/deadline_client.h` first. The heap-dip fix's two-task cap made one
  never-finishing task block every optional kind (review round 1, security
  M3), so routes, weather, logos, the map tiles and the plain-HTTP ISS now
  read through a `DeadlineClient<>` too (`AR_FETCH_HEAD_MS`; a map tile arms
  at its `GET()` because its connection is reused), and every TLS client sets
  `AR_TLS_HANDSHAKE_S` instead of the core's 120 s (`tools/policy-check.sh`
  net-tls-bounds). Its HIL pass is part of HIL 33. Still open: the local
  feeder's plain-HTTP LAN fetch has no header deadline; a LAN host is
  trusted the way the feeder URL is. Since RC10 a feeder that dribbles its
  headers holds 13,168 B of internal RAM for good, not RC9's 368 B, and the
  feeder is never relieved (RC10 security review L-5, declined for v7.3.0:
  it predates RC9, and the fix changes the keep-alive LAN fetch, so it needs
  a slow-header reproduction and its own review). v7.4: arm a header
  deadline at each `GET()` on the reused socket, as the map tiles do.
- **Loop-side heap refusals (RC10 review L-2, round 2 R2-L1 and R2-L2).**
  `tlsGateOpen()` and the ISS's `netSpawnHeapOk()` now count the new task's
  13,168 B, so a fetch that RC10 without them would have spawned and then
  shed inside the task (counted in `airradar_tls_shed`) is now refused in
  loop() before the spawn. Those refusals are counted per episode in
  `airradar_net_spawn_heap_shut_total` (`logic/tls_policy`
  `heapShutNote()`), not per ask, because the map's prefetch asks the gate
  on every pass. An episode ends at the first open verdict made 5 s or more
  after its last refusal, and a refusal 5 s or more after the last one counts
  again, so the count is at most one per 5 s and a shortage that lasts keeps
  counting (round 3, I-R3-2 and I-R3-3). The gauge
  `airradar_net_spawn_heap_shut` is the latest verdict, so a shortage still
  on shows as a 1 (R3-L1). On the cloud feed the counter counts steadily: an
  ISS poll can fall inside the feeder's TLS session (I-R3-1). The
  largest-block floor a spawn needs is 33,648 B, and that is the tight one
  (free needs 59,248 B against an idle ~146 K). A replay of the earlier
  soaks' between-event samples against both floors: RC8's 24 h soak, the
  image nearest RC10, never went under them (287 samples, smallest largest
  block 38,900 B, so about 5 K of margin at the tail); RC7's went under on 6
  of 709, one of them an idle heap (free 137,552 B, largest 32,756 B), so a
  fragmented idle heap can shut the gate, not only a session in progress.
  Expected: the gate is shut on well under 1% of asks, each a short
  deferral (the asker's own 3-30 s retry, or the ISS's next 15 s poll), never
  starvation. If routes or logos visibly lag, read this counter and the
  largest block first.
- **Network task stacks in PSRAM: tried in RC9, reverted in RC10 (rule 45).**
  Moving all six stacks to PSRAM saved 12.8 K of internal heap a task
  (measured 13.0 K) and wiggled the whole screen on the cloud feed, seen in
  both of RC9's cloud sessions and in neither of RC8's, the second pair
  blind. By the rule written before the test, it was reverted, not tuned.
  These variants are **notes for v7.4, not code**, and each needs a measured
  answer to "what does a PSRAM stack put on the MSPI bus while the panel
  DMA runs" before it is tried:
  - PSRAM for only some kinds (the plain-HTTP ISS, or every kind but the
    TLS ones);
  - smaller PSRAM stacks;
  - a static, preallocated per-kind stack (reviewed and declined in RC9:
    the canary fill still runs on every create).

  A candidate is judged the way RC9 was: a blind A/B against the release
  before it on the cloud feed, owner watching, beside `/api/stalls`, which
  cannot see this kind of shake. It is most likely moot after item 1 (own
  the IDF configuration), which also opens a smaller mbedTLS input record.
- **v7.4: the TLS-session internal-heap cliff, and the 30,000 B floor.** A
  drop of 49-76 K on top of a single TLS session's 68-83 K plateau, gone in
  under 10 ms, on RC7, RC8, RC9 and RC10 alike. It is what RC8's deepest
  dips were (2,700 B with only one network task alive), so the two-task cap
  does not remove it. No allocation has failed in any soak or diagnostic,
  and v7.3.0 ships on hard lines with `heap_min` reported, not judged
  (owner decision, 2026-11-24, HIL 33(c)). What the cloud spike diagnostic
  (the 860c758 bench image, a commit on no public branch, 45 min on the
  cloud feed) measured:
  - **Rate and shape.** One cliff in about 360 cloud TLS sessions. Free fell
    from about 61 K to 10,696 and 4,908 B between two 16 ms samples, with a
    `heap_caps` minimum of 1,340 B, and was back above 46 K within about
    5 ms. It was 1,392 ms into the feeder's cloud session, 109 ms after the
    connect: the response body.
  - **What was running.** The feeder and the ISS (the ISS blocked), and the
    `wifi` (prio 23) and `tiT` (lwIP, prio 18) tasks both ready or running.
  - **What it was made of, as far as it was seen.** The trap's walk at
    10,696 B free held about **52 more blocks, averaging about 600 B**, than
    the first walk after recovery (575 against 523 blocks, about 31 K). That
    is not dominated by the 2,432 B RX buffers: 31 K of those would be about
    13 blocks. The cliff's own bottom was not walked by size.
  - **Leads to test, none confirmed:** the Wi-Fi block-ack (AMPDU RX)
    window letting a burst of frames queue at once; the dynamic RX buffer
    count (`dynamic_rx_buf_num`); CSI (`csi_enable = 0` takes a buffer from
    2,432 B to about 1,728 B).
    Each is a Wi-Fi pre-init change. Each moves the boot order, so it needs
    its own HIL pass (rule 2 still applies), and it must track Arduino's
    buffer overrides on every core upgrade.
  - **First, a capture that can tell them apart:** a trap that bins block
    sizes at the bottom of the cliff itself (not just a block count), since
    1,6xx B Wi-Fi frames plus small pbufs and RX buffers give the same total.
  - **Shipped in v7.3.0 (RC11): the RX pool is bounded.** The
    block-size capture has since identified the 2,432 B blocks as the Wi-Fi
    driver's dynamic RX buffers with CSI on, and walked one burst holding 31
    of the 32 (75,392 B). The fix is rule 46, merged from
    `fix/wifi-rx-bound`: 24 dynamic RX buffers and CSI off, set by
    initialising the driver before the core does. What it settled and what
    it did not is in [`hil/v7.3.0.md`](hil/v7.3.0.md) item 34: the bound
    held on every RC11 boot and through the 28.5 h soak with `nomem` 0 and
    no dip, but the daytime cloud-feed soak (i) was blocked by adsb.lol's
    429s, so the cliff is capped, not shown gone. The bench reasoning
    behind 24 is kept below.
    - **The size.** A frame takes 1,728 B of heap, confirmed on the bench,
      and the pool at most about 44 K with companions. 32 buffers of
      2,432 B could take about 80 K.
    - **Why not 16.** The security review (M-1) showed that the mDNS
      action queue alone holds 16, so a full queue, benign or a LAN host's
      flood, could pin every buffer. 24 leaves 6 beside it
      (`investigate-rx-blocks` §8.5, §10.3: private working notes, not
      published).
    - **Measured** (two overnight local-feed bench runs, §9 and §10 of the
      same notes):
      - at 16 buffers, about 100 drops an hour and a sampler low of 42.5 K;
      - at 24, about 11 an hour, a low of 46.2 K, a worst TLS-session
        swing of 96.8 K and `nomem` 0;
      - at both, the cap held, every drop was a benign group burst, and no
        Wi-Fi health line failed.
      28 and 32 buffers would spend 7.3 K of worst-case floor per 4
      buffers to save drops that cost nothing; the pool-size table is in
      rule 46.
    - **The cliff link** is strengthened (medium-high), not demonstrated.
      Benign bursts alone reach about 25-37 frames, which is 61-90 K at
      2,432 B each, cliff-sized. But every bench run was overnight on the
      local feed.
    - **What was to decide it** (owner-approved, HIL 34; results in the
      HIL record), in order:
      1. the LAN flood test, in three cases, each with a TLS session
         active: mDNS, idle TCP connections, and both;
      2. a daytime cloud-feed soak;
      3. the 33(b) shake check;
      4. the 24 h soak.
      The lows above are not comparable with RC10's daytime ones until the
      daytime soak runs.
  - **The floor is re-derived, not carried over.** Set the 30,000 B line
    again, or a different one, from the measured plateau (68-83 K
    below an idle ~146-147 K) plus the measured cliff with the chosen lever
    applied, less a `/metrics` response in flight, and predict it before
    the soak that tests it (rule 27).
- **v7.4: rewrite HIL item 11 so it can pass as intended.** The row
  (`TESTING.md` §6) asks that `heap_min` and `heap_largest` stay above
  `AR_TLS_HEAP_FLOOR` and `AR_TLS_BLOCK_FLOOR` for the whole soak. But
  `heap_min` is the all-time low, reached inside a TLS session, and the
  floors only gate the *start* of an optional fetch, so the deepest moment
  of any one session in 24 h decides the row: every RC has missed it, RC11
  at 25,988 B against 46,080, and v7.3.0 was judged on HIL 33(c)'s hard lines
  instead (owner decision, 2026-11-24). The rewrite should test each
  number against the line it is meant for: free and largest block
  sampled while no network task is alive, against the two floors; the
  in-session low against the session floor re-derived in the item above,
  written down before the soak (rule 27); and `heap_largest` recorded
  every time (it was not on the RC11 soak boot).
- **A forged base map, once cached, stays.** Tiles come over TLS with no
  certificate check, like every fetch here. An attacker on the path of one
  successful fetch (an open network at first run, a hostile router) can serve
  15 valid JPEGs that the no-data and identical-tile guards pass — flat dark
  tiles are deliberately accepted as open water — and the result is stitched,
  cached with a valid trailer and, by rule 24, never refetched while the
  recipe, range and home are unchanged: an attacker-chosen picture inside the
  disc across reboots. Display integrity only; the parser chain held under
  every test and fuzz run (security review S-S2, LOW, accepted). Two fixes,
  the owner's call:
  - **pin one trust anchor for the tile client only**: Amazon Root CA 1
    (about 1.2 KB of PEM, `setCACert`) for `server.arcgisonline.com`, which
    closes it for the map at the cost of one certificate in flash, a
    verification in the handshake the TLS gate already budgets, and a
    firmware update if Esri's CDN ever changes CA;
  - **a cache lifetime**: refetch a verified file, say, weekly — which does
    not stop the forgery but makes it heal by itself.
  Testable only on a bench: a TLS server with a self-signed certificate
  serving flat dark tiles gives `reason="ok"` and a `/mp/r*` file today, and
  `tile_fetch_failed` with no write once pinned.
- **`net/maptiles.cpp` and `ui/ui_scope.cpp` are past their size limits.**
  maptiles was 764 lines after the per-tile decode moved to `net/tile_slot`
  and is 804 at release, with `buildMosaic` at 93; the next map change
  should move the flash cache code out too. ui_scope is 880 lines at
  release, over the 800 cap since before v7.3.0 (876 at the code review),
  and wants its map image and credit split out
  (code review C-L10). The vendored
  `third_party/tjpgd/ar_tjpgd.c` is 1,129 lines and kept whole on purpose.
- **v7.4: test R2-1b, the slow-request variant of the flood finding.** A
  LAN client that sends a valid request line and then dribbles the rest of
  its head in small segments might hold Wi-Fi receive buffers while the
  console waits for the head, and with enough of them pin the pool and slow
  the feeder. Rated LOW and provisional by the security review; v7.3.0
  ships with it untested (owner decision, 2026-11-28; HIL record 34 (h)).
  The test runs under the flood test's existing review rules: predictions
  written first, the security reviewer's review of the tool change, the
  owner's OK and the existing caps. A confirmed result makes it MEDIUM.
  Candidate levers if it is confirmed: a shorter deadline while the head is
  incomplete, fewer request slots, or refusing a slot that has queued many
  segments for few bytes.
- **Release provenance and downgrades (release security review, INFO-1
  and INFO-2).** `tools/release-build.sh` does not refuse a dirty tree and
  its log records no commit or library versions, so a release is proved
  component by component but not tied to a SHA: make it print
  `git rev-parse HEAD`, refuse uncommitted changes and record the library
  versions. And the OTA signature binds the key, not the version, so any
  signed image installs over a later one; harmless while v7.3.0 is the only
  signed release, it needs a version check once a second one exists.

  That leaves most of provenance out. The review of the public repository
  (2026-11-28) added the points below. The target they belong to is already
  written down in [`TESTING.md` §5](TESTING.md#5-releases): a CI build,
  keyless signatures, a provenance attestation, an SBOM and a verify
  document.
  - **The first install trusts only the GitHub account and the Pages site.**
    The merged image is not signed, and ESP Web Tools' manifest has no hash
    field, so nothing on the installer's path checks the image
    (`flasher/README.md`). [`VERIFY.md`](VERIFY.md) is how to check a
    download by hand.
  - **Tags and release assets must not be movable.** Rules on `main` and the
    `v*` tags that block force-push and deletion, and immutable releases.
  - **The tags are not signed.** All eight are annotated and unsigned, so a
    tag does not prove who made it.
  - **Key custody.** The OTA release key is held on the owner's Mac
    (`TESTING.md` §5.1). What a lost key means is written down
    (Known-unsolved, above). What a compromised one means is not: the device
    accepts any image signed by the key compiled into it
    (`svc/ota_pubkey.h`), there is no revocation, and a key change needs a
    release that devices accept under the old key (rule 32).
  - **No published record of the toolchain.** The release log names the
    AirRadar version, the core version and the esptool version. Record with
    each release the `arduino-cli` version, the library versions
    (`arduino-cli lib list --format json`), the core index checksums and the
    full hash of the unsigned app.
  - **The build stamp.** It has to go before a third party can rebuild a
    release and compare the unsigned app (the v7.4 list, above).
- **History rewrite: done on 2026-11-28.** It removed real captures and
  personal values from old commits, and every commit id from before that date
  changed. A copy cloned before then still holds the old commits, and a
  rewrite cannot recall it.
- **The WebServer slow-client mitigation leaves a residue.** `GatedWebServer`
  bounds what an *unauthenticated* client can cost, but the stock server is still
  underneath:
  - an authenticated `/update` still holds `loop()` while it uploads, so the
    panel pauses for the length of the upload. It shows a one-time
    *UPDATING FIRMWARE* card while it does, so the pause is not mistaken for a
    hang. It no longer goes through the stock parser, though: the gate reads its
    body itself, and a stalled or malformed upload ends within 5 s of its last
    byte and 2 minutes overall;
  - a client that reads its response slowly is cut off after 1.5 s (10 s for
    `/screen.bmp`, which needs a password). It can still request again at once,
    so a client that never reads holds `loop()` for about 1.5 s per request and
    lets one pass run in between;
  - four connections can fill the gate's slots and deny the console, though not
    the panel;
  - a request head longer than one TCP segment is refused with 431.

  A full fix means replacing the server.
- **The local feeder's header phase has no overall deadline.** Every body
  read has one, and since RC9 every other fetch reads its headers through a
  `DeadlineClient<>` (above). The feeder's keep-alive LAN fetch still goes
  through `handleHeaderResponse`, which restarts its timer on each header
  line, so a LAN host that sends a header line every few seconds is
  unbounded (RC10 security review L-5, above).
- **A 404 route is cached with no expiry for the rest of the boot.** A
  callsign adsbdb did not know is stored as an empty route and not asked
  again until its record is evicted from the 192-entry table or the device
  restarts (the table is RAM only since v7.3.0, so a reboot clears it). A
  TTL needs a field in the 48-byte record.
- **A corrupted cache partition needs a manual erase.** The partition is
  formatted only when it is fully erased (CLAUDE.md rule 38), so one damaged
  by, say, a power cut during its first format stays unmounted, with the caches
  off and everything else working, until it is erased with esptool
  (`firmware/BUILD.md` §E). A console "format cache" action with an explicit
  confirmation would remove the need for a cable.
- **The open console still allows some things without a password.** These are
  the owner's design, and the review's remaining gaps:
  - `GET /api/config` shows the feeder URL (since R2-S5 without any
    `user:pass` in it), the SSID and the static addressing. Neither the home
    position (R2-S6) nor the traffic list (R3-S3) is served without a
    password; `/api/state`, `/metrics` and `/api/stalls` keep aggregate
    counts only. `/api/stalls` leaves out its event list, whose flush
    bounding boxes could place an aircraft on the scope (R4-S2).
  - The settings write limiter is one for the device, so a LAN client that
    changes a setting every 3 s keeps the owner's own passwordless saves at
    429, and a home move by anyone locks home moves for a minute (R3-S6,
    LOW, accepted). A request that changes nothing named is no longer
    counted; a password removes the limit.

## Shipped

**v7.1** — military flag · spatial label decluttering (nearest-first, 46 px
exclusion, capped at 8; "nearest N" was tried and is *worse*, because the
nearest targets are by definition clustered at the centre) · feeder msg/s in
the status line · airframe names · full-bleed base map with a coverage lens ·
FATFS caches for maps, logos and routes (logos and routes are RAM only since
v7.3.0: every flash write shakes the screen, rule 22) · legend overlay ·
desktop web console.

**v7.2 – v7.2.3** — the internal-heap drain, the whole-screen shake and an
oversized repaint, all three measured rather than guessed at
([`V7_PORT.md`](V7_PORT.md) notes 12–14) · weather row · clock and time zones.

**v7.2.4** — a 40-finding design review: type scale, contrast, the two-column
Selected card, label side-selection, the bearing bezel, and a card-clipping bug
that came down to LVGL's content box subtracting the border as well as the
padding.

**v7.2.5** — a second audit, 31 findings. The panel stopped asserting things it
could not know (nearest-40 selection, `OF n` disclosure, `LIVE` on a departed
pin), gained an approach readout and one hour of traffic history, and the
console became usable on a phone.

**v7.3.0** — the security review, and every HIGH and MEDIUM firmware and
flasher finding it returned. The console refuses firmware, Wi-Fi, network,
MQTT and password changes until a password is set on the touchscreen, and the
panel shows a banner until then. Passwords are 8–64 characters, logins back
off, upstream strings are escaped, the console runs under a nonce CSP, and
`/api/probe` is POST-only. A slow client can no longer hold the loop, and
`/api/heapwalk` is a bench-only build. OTA images are signed, and rollback
works. Every PNG is validated before decode. The feed is streamed per
aircraft, and the cloud fallback is used only when the feeder is unreachable.
Every upstream body has a deadline, and caches prove what they hold. The
README images are synthetic. ESP Web Tools is vendored with a CSP and hashes.
Release builds carry no host paths and are signed by script. A repo-policy
check holds all of it. See [`HISTORY.md`](HISTORY.md).
