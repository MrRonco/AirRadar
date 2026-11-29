# CLAUDE.md — engineering contract

> This file is the working contract for AirRadar's maintainer and for the AI
> assistant that works on the code with them. It is loaded into every working
> session, so it is technical and dense by design. If you are visiting:
>
> - to **use** AirRadar, start at [`README.md`](README.md);
> - to **contribute**, read [`CONTRIBUTING.md`](CONTRIBUTING.md), then
>   [Threading contract](#threading-contract) and [Conventions](#conventions);
> - to **port** to this board, read the [rules index](#rules-index) and
>   rules 1 to 10.

Working notes for modifying AirRadar. **This file is deliberately not an
introduction to the project** — [`README.md`](README.md) covers what it is, the
hardware, installation, data sources and the HTTP API, and duplicating any of
that here would only create two versions to keep in sync.

What lives here is the part you cannot infer from the code: the rules that cost
a real debugging session to learn, the threading contract, and the conventions
that keep the renderer from fighting the panel DMA.

| Looking for | Go to |
|---|---|
| What the project is, install, endpoint list | [`README.md`](README.md) |
| Which document is for whom | [`docs/README.md`](docs/README.md) |
| Installing, first boot, updating a device | [`docs/INSTALL.md`](docs/INSTALL.md) |
| What each screen shows | [`docs/SCREENS.md`](docs/SCREENS.md) |
| Console access model, request bounds, `/metrics` series | [`docs/WEB_CONSOLE.md`](docs/WEB_CONSOLE.md) |
| Exact build, FQBN, `lv_conf.h` placement | [`firmware/BUILD.md`](firmware/BUILD.md) |
| Pin map, panel timings, GT911 reset sequence | [`docs/HARDWARE.md`](docs/HARDWARE.md) |
| How it works, repo layout | [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) |
| v7 module tree and the port's findings | [`docs/V7_PORT.md`](docs/V7_PORT.md) |
| Version-by-version narrative | [`docs/HISTORY.md`](docs/HISTORY.md) |
| A short list of changes per release | [`CHANGELOG.md`](CHANGELOG.md) |
| What is shipped, parked and blocked | [`docs/ROADMAP.md`](docs/ROADMAP.md) |
| Tests, CI gates, review and release flow | [`docs/TESTING.md`](docs/TESTING.md) |
| How to check a download | [`docs/VERIFY.md`](docs/VERIFY.md) |
| The v7.3.0 review's findings, by id | [`docs/security/v7.3.0-review.md`](docs/security/v7.3.0-review.md) |

Current version **v7.3.0**. The firmware is an LVGL 8.3 application under
`firmware/AirRadar/`; the root `AirRadar.ino` is the **legacy v6** single-sketch
app, kept only as the reference for proven data and bring-up logic. The rules
below apply to both.

Three things about the toolchain that bite and are easy to miss: the esp32 core
is pinned at **3.3.10**, `firmware/lv_conf.h` must be copied *beside* the lvgl
library folder or the build fails with missing symbols, and on core 3.3.x the
FQBN no longer takes `FlashFreq` — `FlashMode=qio` already means QIO 80 MHz.

## Rules index

Rule numbers never change: code, tests and documents cite the rules as
"rule N". The area says where a rule bites: **display** (panel, touch and
LVGL), **memory** (internal RAM, PSRAM, flash and its caches), **network**,
**web** (the console and its API), **OTA**, **build** and **process**.

| No. | Rule | Area |
|---|---|---|
| 1 | [PSRAM must be OPI PSRAM](#1-psram-must-be-opi-psram) | build |
| 2 | [`WiFi.setSleep(false)` after every connect](#2-wifisetsleepfalse-after-every-connect) | network, display |
| 3 | [`freq_write` is 14 MHz](#3-freq_write-is-14-mhz) | display |
| 4 | [The GT911 address is latched from the INT pin at reset](#4-the-gt911-address-is-latched-from-the-int-pin-at-reset) | display |
| 5 | [`Wire.end()` after the CH422G writes](#5-wireend-after-the-ch422g-writes) | display |
| 6 | [No direct-drawn LCD text inside the plot rectangle](#6-no-direct-drawn-lcd-text-inside-the-plot-rectangle) | display |
| 7 | [FreeSans GFX fonts are 7-bit ASCII](#7-freesans-gfx-fonts-are-7-bit-ascii) | display |
| 8 | [LVGL flag writes invalidate unconditionally](#8-lvgl-flag-writes-invalidate-unconditionally) | display |
| 9 | [The LVGL draw buffer is 48 KB of internal SRAM](#9-the-lvgl-draw-buffer-is-48-kb-of-internal-sram) | memory, display |
| 10 | [`lcd.setSwapBytes(false)`: the byte swap is in `flush_cb`](#10-lcdsetswapbytesfalse-the-byte-swap-is-in-flush_cb) | display |
| 11 | [Check the TLS gate in loop context before spawning a task](#11-check-the-tls-gate-in-loop-context-before-spawning-a-task) | memory, network |
| 12 | [A blip holder must bound its children](#12-a-blip-holder-must-bound-its-children) | display |
| 13 | [LVGL flex overflows; it does not shrink](#13-lvgl-flex-overflows-it-does-not-shrink) | display |
| 14 | [A blank secret field must never overwrite the stored secret](#14-a-blank-secret-field-must-never-overwrite-the-stored-secret) | web |
| 15 | [The CSRF guard compares origins exactly, after validating Host](#15-the-csrf-guard-compares-origins-exactly-after-validating-host) | web |
| 16 | [All chrome is composited once at boot](#16-all-chrome-is-composited-once-at-boot) | display |
| 17 | [`vTaskDelete(NULL)` skips every C++ destructor in that scope](#17-vtaskdeletenull-skips-every-c-destructor-in-that-scope) | memory |
| 18 | [Instrumentation that is never incremented reads as a measurement](#18-instrumentation-that-is-never-incremented-reads-as-a-measurement) | process |
| 19 | [`lv_obj_move_foreground()` invalidates the whole parent](#19-lv_obj_move_foreground-invalidates-the-whole-parent) | display |
| 20 | [`LV_INV_BUF_SIZE` overflow repaints the entire screen](#20-lv_inv_buf_size-overflow-repaints-the-entire-screen) | display |
| 21 | [Instrument before hypothesising](#21-instrument-before-hypothesising) | process |
| 22 | [Every FATFS write starves the panel DMA](#22-every-fatfs-write-starves-the-panel-dma) | memory, display |
| 23 | [Shake vs flicker is the triage](#23-shake-vs-flicker-is-the-triage) | display |
| 24 | [A cache key must cover the recipe, not just the inputs](#24-a-cache-key-must-cover-the-recipe-not-just-the-inputs) | memory |
| 25 | [Whoever decides whether a label appears must decide where](#25-whoever-decides-whether-a-label-appears-must-decide-where) | display |
| 26 | [LVGL's content box subtracts the border as well as the padding](#26-lvgls-content-box-subtracts-the-border-as-well-as-the-padding) | display |
| 27 | [A measurement needs its correct value known in advance](#27-a-measurement-needs-its-correct-value-known-in-advance) | process |
| 28 | [The merged image must be merged with `--flash-mode keep`](#28-the-merged-image-must-be-merged-with---flash-mode-keep) | build |
| 29 | [A disclosure must compare the same population over the same window](#29-a-disclosure-must-compare-the-same-population-over-the-same-window) | display |
| 30 | [Validate the whole string, not the first character](#30-validate-the-whole-string-not-the-first-character) | web |
| 31 | [The core confirms every OTA image unless `verifyRollbackLater()` is overridden](#31-the-core-confirms-every-ota-image-unless-verifyrollbacklater-is-overridden) | OTA |
| 32 | [OTA images are signed, and the device holds back the last 512 bytes](#32-ota-images-are-signed-and-the-device-holds-back-the-last-512-bytes) | OTA |
| 33 | [The console runs under a nonce CSP: no `on*=` or `style=` attributes](#33-the-console-runs-under-a-nonce-csp-no-on-or-style-attributes) | web |
| 34 | [A request head must fit one TCP segment](#34-a-request-head-must-fit-one-tcp-segment) | web |
| 35 | [A provider can answer 200 with a valid image that is not a map](#35-a-provider-can-answer-200-with-a-valid-image-that-is-not-a-map) | network |
| 36 | [A parser's buffer does not bound the body, and a parse failure is not an outage](#36-a-parsers-buffer-does-not-bound-the-body-and-a-parse-failure-is-not-an-outage) | network |
| 37 | [A cache file must prove what it holds](#37-a-cache-file-must-prove-what-it-holds) | memory |
| 38 | [Format the cache partition only when it is erased](#38-format-the-cache-partition-only-when-it-is-erased) | memory |
| 39 | [Stop a connect attempt before scanning](#39-stop-a-connect-attempt-before-scanning) | network |
| 40 | [Every way off a screen goes through one gate](#40-every-way-off-a-screen-goes-through-one-gate) | display |
| 41 | [adsb.lol answers HTTP/1.0 with 426, and `getStream()` does not de-chunk](#41-adsblol-answers-http10-with-426-and-getstream-does-not-de-chunk) | network |
| 42 | [A raw lwIP call needs the TCPIP core lock](#42-a-raw-lwip-call-needs-the-tcpip-core-lock) | network |
| 43 | [The core stops reconnecting after some disconnects, so the app rejoins on its own](#43-the-core-stops-reconnecting-after-some-disconnects-so-the-app-rejoins-on-its-own) | network |
| 44 | [The internal-heap trap is release code](#44-the-internal-heap-trap-is-release-code) | memory |
| 45 | [Network task stacks stay in internal RAM](#45-network-task-stacks-stay-in-internal-ram) | memory, display |
| 46 | [The Wi-Fi RX pool is bounded at boot; nothing may re-initialise Wi-Fi](#46-the-wi-fi-rx-pool-is-bounded-at-boot-nothing-may-re-initialise-wi-fi) | network, memory |

The rules cite review findings by id (R2-S1, M-1 and the like). Those ids are
listed in [`docs/security/v7.3.0-review.md`](docs/security/v7.3.0-review.md);
the review reports themselves are not published. Rule 46 cites
`investigate-rx-blocks`, which is private working notes, not published.

## Non-negotiable rules (each one was a real debugging session)

### 1. PSRAM must be OPI PSRAM

**PSRAM must be OPI PSRAM.** Wrong/missing → the 800×480 background sprite fails to
allocate → black screen or boot loop. This is the first thing to check on any
"screen is black" report.

### 2. `WiFi.setSleep(false)` after every connect

**`WiFi.setSleep(false)` after every connect.** Modem-sleep wake bursts contend with
the RGB panel's continuous PSRAM DMA (~32 MB/s) and cause visible screen wiggle.

### 3. `freq_write` is 14 MHz

**`freq_write = 14 MHz`** in the panel config. 16 MHz produced pixel drift on this
unit; drop to 12 MHz if drift ever returns.

### 4. The GT911 address is latched from the INT pin at reset

**GT911 address is latched from the INT pin at reset.** Left floating it's a coin
flip (0x5D/0x14) per power cycle. `ch422g_init()` performs a controlled reset —
INT driven low while TP_RST pulses — pinning **0x5D** every boot. On a different
board sample with dead touch, change `TOUCH_I2C_ADDR` to 0x14: v7's is in
`src/hal/hal_display.cpp`, v6's in `LGFX_Waveshare_7.h`.

### 5. `Wire.end()` after the CH422G writes

**`Wire.end()` after the CH422G writes.** LovyanGFX's own I2C driver owns the bus
afterward for the GT911. Do not reintroduce `Wire` at runtime (e.g., for backlight
tricks) without rethinking bus ownership.

### 6. No direct-drawn LCD text inside the plot rectangle

**No direct-drawn LCD text inside the plot rectangle** (`PLOT_X/Y/W/H`,
currently 200,22,400,408). The radar sprite is pushed every ~2 s and erases it.
Dynamic text either goes *into* the plot sprite or lives outside the rect.
(This was the disappearing range-pill bug.)

### 7. FreeSans GFX fonts are 7-bit ASCII

**FreeSans GFX fonts are 7-bit ASCII.** No degree symbol (0xF8) or other high
glyphs — they render as garbage boxes.

### 8. LVGL flag writes invalidate unconditionally

**(v7) LVGL flag writes invalidate unconditionally.** `lv_obj_add_flag`/
`clear_flag` repaint the object even when the flag already had that value.
`setHidden()` was called every tick on the map image, so the whole 392×392
map repainted ~4×/s (~2.5 MB/s of PSRAM traffic against a panel DMA that
needs 25 MB/s) — that was the "wiggle", and it's why it only ever appeared
once a map image existed. Every dynamic LVGL write must be change-cached,
flags included.

### 9. The LVGL draw buffer is 48 KB of internal SRAM

**(v7) The LVGL draw buffer is 800×30 (48 KB) internal SRAM — not 60 lines.**
96 KB starved everything else: internal heap settled ~17 KB, permanently
below `AR_TLS_HEAP_FLOOR`, so routes/weather/logos were shed forever and the
device eventually rebooted. It must stay in internal SRAM (PSRAM buffers
contend with the panel DMA), just not that large.

### 10. `lcd.setSwapBytes(false)`: the byte swap is in `flush_cb`

**(v7) `lcd.setSwapBytes(false)` — we byte-swap in `flush_cb` ourselves.**
With the flag on, LovyanGFX resolves `pushImage` through the `rgb565_t`
pixelcopy specialisation, which sets `no_convert=false` and skips
`Panel_FrameBufferBase::writeImage`'s per-row `memcpy` — every flushed pixel
became an individual convert-and-store into PSRAM. Swapping in internal SRAM
first keeps the bulk `memcpy`. `halReadRect()` undoes it for `/screen.bmp`.

### 11. Check the TLS gate in loop context before spawning a task

**(v7) Check the TLS gate in LOOP context before spawning a task.**
Network tasks take a 12 KB *internal* stack; spawning one only to discover
the gate is shut burns the very RAM the gate protects (~80 no-op
create/destroy cycles a minute — the fragmentation engine that pinned
`heap_largest` at 10 KB). Use `tlsGateOpen()`. The gate tests free size *and*
largest free block, because mbedTLS needs a ~16.4 KB contiguous buffer.
(v7.3: still 12 KB internal. RC9 moved it to PSRAM and that wiggled the
screen, so it was reverted (rule 45). The gate must now count the task it
is about to create: a loop pass that saw 45-58 KB free spawned a task that
took 13,168 B, and the task's own check then shed it. `tlsGateOpen()`
adds `AR_NET_TASK_INTERNAL_B` to both floors (`logic/tls_policy`
`tlsSpawnHeapOk()`), and the plain-HTTP ISS, which asks no TLS gate,
asks `netSpawnHeapOk()` with the same cost (RC10 review L-2, L-3). Such a
refusal happens before any task exists, so `airradar_tls_shed` never sees
it; `airradar_net_spawn_heap_shut_total` counts it once per episode, not
per ask, because the map's prefetch asks every pass (round 2, R2-L2).)

### 12. A blip holder must bound its children

**(v7) A blip holder must bound its children.** `lv_obj_move_to()`
invalidates only the holder's own rect — `lv_obj_move_children_by()` shifts
children without invalidating them — so a label hanging outside leaves a
ghost at its old position.

### 13. LVGL flex overflows; it does not shrink

**(v7) LVGL flex overflows; it does not shrink.** A child wider than its
parent is not compressed, it spills — and a `SIZE_CONTENT` parent can
*under-measure* and clip a child that was itself sized correctly. When a value
looks truncated, measure the label with `lv_obj_update_layout()` before
blaming the font: twice now the label was fine and the parent was the bug.
Fixed-width keys (`SET_KEY_W`) plus `LV_LABEL_LONG_DOT` beat hoping.

### 14. A blank secret field must never overwrite the stored secret

**(v7.1) A blank secret field must never overwrite the stored secret.**
`handleWifi` wrote `server.arg("pass")` unconditionally, and the field renders
blank *by design* so the password is not served back — so saving any unrelated
Wi-Fi setting silently erased the key. Guard every write with `if (pw.length())`.

### 15. The CSRF guard compares origins exactly, after validating Host

**(v7.1) The CSRF guard must compare origins exactly.** A substring/`indexOf`
check on the Host header passes `http://airradar.local.evil.com`. Build the
two acceptable origins (`http://` + Host, `https://` + Host) and compare whole.
**(v7.2.4) But an exact match against Host is still not a guard.** Origin and
Host are BOTH the requester's to choose, so all that test ever proved is that
they agree — and under DNS rebinding they agree perfectly: the browser sends
`Host: evil.com` with `Origin: http://evil.com`, the compare passes, and with
no panel password `authed()` then returns true for `/update`. Validate **Host
against the names this device answers to** (mDNS name, bare label,
`WiFi.localIP()`) *before* anything else; that is the anchor the origin test
hangs off. Absent Host is allowed on purpose — every browser sends one, so
rejecting buys nothing, and a client that omits it cannot be rebound.

### 16. All chrome is composited once at boot

**All chrome is composited once at boot** (`buildChrome()` → `bg` sprite): gradient,
decorative rings, radar rings, frosted cards. Glass = per-pixel blend of the card
over the background; **alpha 185 in `glassRect()` is the frost-opacity knob**,
±noise, top highlight, bottom shade. Chrome changes require editing `buildChrome()`
and any dependent `restore()` rectangles together.

### 17. `vTaskDelete(NULL)` skips every C++ destructor in that scope

**(v7.1) `vTaskDelete(NULL)` skips every C++ destructor in that scope.**
It never returns, so a `DynamicJsonDocument` (or any RAII object) declared in
a task function leaks its heap buffer on every single run. This was the
entire "mysterious ~72 B/s drain": `issTask` leaked `kIssDocBytes` once per
15 s poll — 1088 B with allocator overhead, **72.5 B/s**, against a measured
72.7 B/s. `wxTask` and `routeTask` had it too (routeTask on four separate
exit paths). Found with `heap_caps_walk()`, whose surviving blocks literally
read `iss_position.latitude.51.4031`. Either scope the object in a nested
block, or put the body in a helper function and call `vTaskDelete` in the
wrapper. **`fetchTask` was never affected** — its document lives inside
`fetchAircraft()`, which returns normally. (v7.3: tasks now end in
`netTaskPark()`, rule 45, which never returns either. Same rule.)

### 18. Instrumentation that is never incremented reads as a measurement

**Instrumentation that is never incremented reads as a measurement.**
`g_heapDeltaIss`/`g_issRuns` were declared, published to `/metrics` and never
written, so "ISS contributes exactly 0" was a hardcoded zero. The drain was
blamed on the feeder for three sessions because the feeder owned the only
working counter. Also note a fixed-cadence subsystem makes any time-linear
drain *look* per-poll: 72.7 B/s × 2 s = 145 B "per feeder poll" is the same
number, not evidence.

### 19. `lv_obj_move_foreground()` invalidates the whole parent

**(v7.2) `lv_obj_move_foreground()` invalidates the WHOLE PARENT.**
It calls `lv_obj_move_to_index`, whose last line is
`lv_obj_invalidate(parent)` (lvgl 8.3 `lv_obj_tree.c:216`). `blipBuild` did
this twice per new aircraft to keep the ISS marker on top, and the parent is
`s_clip` — the 424x424 disc. Every newly seen aircraft therefore repainted
the whole scope plus, via the count/nearest change, the Overview card:
~200,000 px, 52% of the screen, ~120 ms. That was the intermittent glitch
that survived three wrong hypotheses. Worse, the ISS is hidden except for a
few passes a day, so almost every one of those repaints reordered an
invisible object. **(v7.3.0) Deferring the raise was not enough.** The
pool was still created lazily, so each new holder landed above the range
numerals and the ISS, and a deferred one-shot raised them again after
every new pool high. That is the random **188,356 px** refresh (bbox
`183,23-616,456`, `n=8` in `/api/stalls`), most frequent soon after boot,
plus a second one per new holder while the ISS was up. Now nothing in
`s_clip` changes z-order at runtime: `scopeBuild()` creates all
`AR_MAX_TRACKS` holders, hidden, between the rose and the numerals, so the
order is final from the first frame. That costs ~1.1 KB of PSRAM per
holder, ~45 KB in all, and no internal heap. **Set z-order by creation
order at build; never reorder a child of a large parent at runtime.**
`desktop --check discraise` pins the order and the repaint.

### 20. `LV_INV_BUF_SIZE` overflow repaints the entire screen

**(v7.2) `LV_INV_BUF_SIZE` overflow repaints the entire screen.** Exceed it
in one refresh period and LVGL discards every pending area and invalidates
the whole display (`lv_refr.c:256`). The default is 32; nine blips plus ~20
card labels on a 250 ms tick sits near that. Raised to 64 in `lv_conf.h`.
Symptom is a 384,000 px / ~230 ms flush with bbox `0,0-799,479`.

### 21. Instrument before hypothesising

**Instrument before hypothesising.** Three confident explanations for the
glitch were wrong — observer polling, TLS handshake load, logo decode — and
each cost a round trip. `/api/stalls` (per-stage loop timing plus flushed
pixels and their bounding box) identified it in two readings. The bbox
`13,23-616,456` named the two regions outright, and the arithmetic then
matched to within 2%. Same lesson as rule 18.

### 22. Every FATFS write starves the panel DMA

**(v7.2) EVERY FATFS write starves the panel DMA — the whole screen shakes.**
Flash and PSRAM share the MSPI bus, and `CONFIG_SPI_FLASH_AUTO_SUSPEND` is
**not set** in the prebuilt arduino-esp32 3.3.10 libraries (verified in the
shipped sdkconfig), so a flash operation cannot be suspended to let cache
traffic through. Measured: **~150–220 ms of blocked bus per write, almost
independent of size** — it is sector erase plus FAT metadata, not bytes.
A 2,592-byte logo cost 222 ms; a 9 KB route table cost 327 ms.
Consequences: **chunking a small write makes it worse** (five 2 KB writes
cost more than one 9 KB write — this was tried and reverted; the map chunks
only because its write is 750 KB, where size genuinely dominates), and the
only lever at small sizes is **frequency** — and frequency ran out. The
v7.3.0 release candidates wrote the route cache at most once per 4 h and
logos one per 45 s, behind a shared 5 s guard, and a 21 h soak still
logged 16 logo shakes and 9 route-cache shakes (the new logo header check
had made every v7.2.6 file stale, so each was saved again). A timer's
semantics were its cost: timing the route flush from the *first* store
(rc2) shook every 15 min all day. Two cures were measured on the panel
and failed: XIP from PSRAM (the CPU runs on, the panel still starves)
and esp_lcd bounce buffers (the refill already overruns its 586 µs slot
at idle). So since v7.3.0 **logos and routes are RAM only**, and the map
cache is the one thing that writes FATFS while the panel runs: after a
range or location change, a recipe bump, or a boot with no valid cache
(`tools/policy-check.sh` `fatfs-owner` is the tripwire for it: it trips on
the ordinary ways in, not on a macro, a function pointer or a wrapper, so
review still holds the line). A new persistent tier is a new shake, and
needs a reason that beats one.

### 23. Shake vs flicker is the triage

**Shake vs flicker is the triage.** A *whole-screen shake* is the RGB panel's
DMA starved of PSRAM bandwidth — look for MSPI contention: flash writes, or
rule 2's modem sleep. A *local flicker or tear* is an oversized LVGL repaint —
look at invalidation. Six hypotheses were spent chasing repaints before the
owner said "the entire screen shakes", which eliminated rendering outright in
one sentence. The measurable signature of the shake is a **long stall with
ZERO pixels flushed** (`/api/stalls`), which every repaint metric is
structurally blind to.

### 24. A cache key must cover the recipe, not just the inputs

**(v7.2.4) A derived-artefact cache key must cover the RECIPE, not just the
inputs.** `/mp/key` held `lat,lon`, so changing the tile style or the tint
ramp would have left every device that already had a cache showing the old
map **forever** — the fetch never runs, so there is nothing to notice, no
error, and no way to tell from the panel that the new code is even running.
Bump `AR_MAP_RECIPE` whenever the style, the tint or the resample changes.
Since v7.3 the recipe is checked per file, in the trailer (rule 37);
`/mp/key` decides only the place, so a recipe bump refetches each range
and overwrites it in place rather than wiping. Any future persistent tier
has the same trap, and upgraded partitions already hold the dead `/lg/`
and `/rt/tbl` files of the RAM-only tiers (rule 22) for it to fall into.

### 25. Whoever decides whether a label appears must decide where

**(v7.2.4) Whoever decides WHETHER a label appears must decide WHERE.** The
declutter pass chose which callsigns to draw; `blipLabelSide` independently
chose which side each one hung on, knowing only about the disc edge and the
range numerals. The two answer the same question — is there a free side —
so the moment the numeral test was corrected (it was using a 93 px
callsign-sized box for a 24 px numeral), a freed label flipped straight into
its neighbour. The pass now tries both sides against real rectangles and
carries its answer to `blipPlace`.

### 26. LVGL's content box subtracts the border as well as the padding

**(v7.2.4) LVGL's content box subtracts the BORDER as well as the padding.**
`st_card` sets `pad_all 16` *and* `border_width 1`, so a 168 px card gives
its children **134**, not 136. `CONTENT_W` counted only the padding, and
every element positioned from it sat 2 px too far right and lost its last
two columns: the operator tile's right border vanished outright while its
corner arcs survived (they curve inward from the cut), and right-aligned
values lost the final antialiased column off a `3` or a `°`.

### 27. A measurement needs its correct value known in advance

**(v7.2.4) A measurement can only falsify a layout bug if the correct value
is known IN ADVANCE.** Rule 26 was invisible for a whole review because the
probe used was right-aligned *text*, and clipped text ends exactly where
unclipped text would — at the clip. Every reading agreed with itself and
proved nothing. What broke it open was the tile's **border**, whose correct
x is arithmetic rather than glyph metrics: it read 737 where the constant
predicted 736. Prefer a probe whose expected value you can compute; when a
measurement can't come out wrong, it isn't evidence.
Corollary: the harness had rendered this in every screenshot all along. A
faithful renderer does not help if nobody knows what to compare against.

### 28. The merged image must be merged with `--flash-mode keep`

**(v7.2.4) The web flasher's merged image must be merged with
`--flash-mode keep`.** `--flash-mode qio` patches byte 2 of the BOOTLOADER
header at offset 0, and the ROM reads that byte to configure the flash
interface before it loads anything. This board's core builds its bootloader
as **DIO (0x02)**; a QIO header there hangs the ROM and the RTC/TG0
watchdogs reset it forever (`ets_loader.c 78`, no second-stage output).
Every offset, magic, SHA digest and the app itself verify fine — which is
why v7.2.3's published installer shipped broken and nobody noticed: the
owner always flashes over USB with `arduino-cli`, which writes the built
DIO bootloader. Verify a merged image by proving each component is
**byte-identical to the build output**, never by installing it on a working
device: it is a first-install image and the 0xFF padding between components
covers 0x9000-0xdfff, which is NVS. That is a wiped configuration, learned
the expensive way.

### 29. A disclosure must compare the same population over the same window

**(v7.2.5) A disclosure comparing two counts must compare the SAME
population over the SAME window.** The "more aircraft than shown" indicator
first tested `g_inRangeTotal > g_orderN`. Both are counts of aircraft and
the comparison looks obviously right, but one is what the feeder reported
this poll and the other is what survived the filters and the age cutoff — so
the panel confidently announced `OF 6` while showing 9. It was caught only
because `/metrics` prints both numbers side by side, where `in_range 9`
beside `in_range_total 6` is self-evidently impossible. Two variables being
the same *kind* of thing does not make them comparable.

### 30. Validate the whole string, not the first character

**(v7.2.5) Validate the whole string, not the first character.** The
coordinate guard added to `handleSave` accepted `12,34` — it checked that
the field started with a digit and then called `toDouble()`, which silently
parses the leading `12` and discards the rest. The radar moved. Walk every
character, count the digits and the decimal points, and reject on anything
else. This one damaged live stored data during its own test, which is the
argument for testing input guards with input that is *wrong*, not input that
is empty. The panel's own location editor had the same bug through
`atof()` until v7.3 (`12.5.3` saved as 12.5); every entry point now goes
through `logic/validate`'s `parseLat`/`parseLon`.

---

Rules 31-38 came out of the v7.3.0 security review rather than out of a
failure on the panel, which is the point of most of them: they are the
failures nobody would have seen until the day they mattered. Rules 39 and 40
came out of the owner's first-run report on an erased panel, and their
reviews. Rule 42 came out of the RC5 first-install HIL run.

### 31. The core confirms every OTA image unless `verifyRollbackLater()` is overridden

**(v7.3) The core confirms every OTA image before `setup()` runs unless
`verifyRollbackLater()` is overridden.** `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`
is set in the prebuilt bootloader, so rollback looked available. But
`initArduino()` calls the weak `verifyOta()` and marks the running image
valid before a line of ours executes (`esp32-hal-misc.c:314-325`), so an
image that crashed in `setup()` was already the only image. Rollback had
been dead since OTA landed, and only a bad update could have shown it.
`svc/ota.cpp` overrides `verifyRollbackLater()`, and `logic/ota_confirm.cpp`
confirms only after the display is up, one full loop pass has run, and
Wi-Fi has held for 15 s (or 120 s have passed without it). **Never remove the
override**, and never confirm earlier. Corollary: a deliberate reboot inside
that window (a Wi-Fi save seconds after an OTA) also rolls back. USB-flashed
images are never on probation. **(R3-S2) Second corollary: no upload may
start during probation.** `Update.begin()` writes the slot the image came
from, which is what a reset in the window boots, and the signature gates
only the commit -- so an unsigned image written there and then "rejected"
would run after the rollback. `/update` answers 409 until confirmed.

### 32. OTA images are signed, and the device holds back the last 512 bytes

**(v7.3) A signed OTA image is `image ‖ RSA-PSS-SHA256 ‖ zeros to 512`, and
the device holds back the last 512 bytes.** Until v7.3.0, `/update`
installed anything that passed ESP-IDF's format check, and with the default
empty password that meant anything from anyone on the LAN. The format is the
core's own `bin_signing.py`, but not its `installSignature()` path: that
needs the image size up front, and a browser upload of unknown length would
feed the signature into the digest it signs. `logic/ota_frame.cpp` withholds
the trailing block from `Update.write()` and the hash, requires the padding
to be zero and verifies with the core's `UpdaterRSAVerifier`. **(R2-S1) The
commit -- `Update.end(true)`, which is what selects the boot partition -- runs
only in the request's done handler, for exactly one verified file part**
(`logic/ota_upload.cpp`, keyed by the gate's request serial). Committing at a
part's END let a second part in the same request rewrite the slot the first
had just selected, so the next reset booted an unsigned image. `UPDATE_SIGN` comes from `build_opt.h` beside the
`.ino`; `svc/ota.cpp` refuses to compile without it. The public key is
`svc/ota_pubkey.h` (`tools/ota-keygen.sh --header` rewrites it). A key change
needs a release that devices accept under the old key, and **a lost key
means every v7.3.0+ device updates over USB only.**

### 33. The console runs under a nonce CSP: no `on*=` or `style=` attributes

**(v7.3) The console runs under a nonce CSP: never put an `on*=` or a
`style=` attribute in its markup.** The CSP blocks both, and the page reports
nothing: the control just stops working. Turning the CSP on found eight,
among them the four `confirm()` guards on `/net`, `/wifi`, `/update` and
`/forget`, which, blocked, would have let those forms post without asking.
Wire handlers in the script (`data-confirm` and friends), hide with the
`.hid` class, and let `tests/web/console_csp.test.cjs` catch the next one.

### 34. A request head must fit one TCP segment

**(v7.3) A request head must fit one TCP segment.** The core's `WebServer`
reads a whole request, blocking `loop()`, before any handler or `authed()`
runs, so one client dripping a header byte a second could hold the panel.
`GatedWebServer` (`svc/web_gate.cpp`) peeks the socket (`MSG_PEEK` plus
`FIONREAD`, never consuming a byte) and hands a request to the stock parser
only once its head, and a bounded body, has fully arrived; limits are in
`logic/req_gate.cpp`. lwIP peeks a single segment, so a head split across
two is refused with 431. **Do not raise `AR_WEB_HEAD_MAX` above the MSS
(1436).** **Never judge an empty peek truncated.** lwIP fills the socket
from core 0 while `loop()` peeks on core 1, so a request that landed
between the peek and `FIONREAD` read as "nothing peeked, 150 counted" and
a short `GET` got 414, 1 time in 400 (v7.3.0). The `n > 0` guard in
`reqGateInspect` is the fix and holds in either call order; counting
before the peek (`reqGateAvail`) is defence in depth that keeps
`avail > n` meaning a genuinely split head. That lwIP queues a segment
before counting it is read from its source and unverified against the
`liblwip.a` the core ships; the fix does not depend on it.
`/update` never reaches the stock parser (R3-S1, R3-S7): `_parseForm`
waits 5 s per read, and for ever on a body that opens with a good
boundary and then says anything else, before any handler runs. The gate
serves `POST /update` itself, with `logic/multipart` under a 5 s idle
and a 2 min total deadline. An authenticated upload still holds `loop()`
while it lasts. **Everywhere else the body type is a whitelist** (R4-S1):
urlencoded, JSON, text/plain or none, compared after the core's OWN trim,
which is `isspace()` -- SP, HT, LF, VT, FF, CR -- not the SP/HT a header
parser usually skips. The R3-S1 blacklist tested for `multipart/` after
SP/HT, so `<SP><VT>multipart/...` passed it and froze the loop again. The
gate also refuses a bare CR or LF and any other control byte in the head:
the core reads a line up to `\r` and then discards up to `\n`, so a bare
CR hides a whole header line from one parser and not the other. **When a
check stands in front of another parser, mirror that parser's reading
exactly, or accept only what both read the same way.**

### 35. A provider can answer 200 with a valid image that is not a map

**(v7.3) A provider can answer 200 with a valid image that is not a map.**
By November 2026 CARTO's keyless raster tiles all returned the same
2,513-byte "API KEY REQUIRED" PNG: HTTP 200, a well-formed 256x256 image
that passes every decode check. v7.2.6 would have stitched fifteen of them,
and because a cache file is trusted forever, shown the placeholder on that
device permanently. That is why v7.3.0 moved to Esri World Dark Gray Base,
which has a stand-in of its own: past its coverage it serves one light-grey
"Map data not yet available" JPEG (mean luma 204.7 against 65-76 for real
tiles). `logic/tile_guard.cpp` judges PIXELS measured in the mosaic slot:
a tile at or above `AR_TILE_NODATA_LUMA` stops the mosaic, and so does a
mosaic whose every tile has the same CRC. A refused mosaic is never
resampled or written; `/metrics` reports
`airradar_map_status{reason="provider_placeholder"}` for the stand-in and
`identical_tiles` for the CRC rule, which is a suspicion rather than the
provider's mark. (CARTO's ETag rule went with CARTO; Esri's ETags differ
for identical bytes.) Same lesson as RainViewer's "Zoom Level Not
Supported" tile in v7.2.3: a decodable image proves nothing about what it
shows. A mosaic of identical tiles that are each one flat colour is open
water (a receiver at sea), not a placeholder, and is accepted (R2-C3).

### 36. A parser's buffer does not bound the body, and a parse failure is not an outage

**(v7.3) A parser's buffer does not bound the body, and a parse failure is
not an outage.** The feed was deserialised whole into a 64 KB document; at
about 540 B per fully populated aircraft on the device, it overflowed
somewhere between ~120 and ~310 aircraft. The overflow was then handled like
an unreachable feeder, so a busy sky fell back to airplanes.live, whose query
carries the home position. The feed is now streamed one aircraft at a time
into a 2 KB document (`net/feed_stream.h`, `logic/json_walk.cpp`), and
`logic/feed_policy.cpp` allows the cloud only when the feeder could not be
reached or answered something other than 200. A body that arrived and could
not be used is a local fault: it is counted on `/metrics`
(`airradar_feed_parse_failures`), named on the Overview status row
(`FEED · NO ARRAY`, `CUT OFF`, `BAD JSON`, `TOO BIG`, `NO RAM`) and never
leaves the LAN. One exception to "no second try": a 200 with no aircraft
array at all is most likely the wrong one of `/data/` and `/tar1090/data/`,
so the sibling path is tried — and the pass as a whole still counts as
answered, so the sibling's 404 cannot send it to the cloud
(`feedCombineAlt`, R2-C4).

### 37. A cache file must prove what it holds

**(v7.3) A cache file must prove what it holds, in the same write that
stores it.** Rule 24 put the recipe in the key, but nothing checked the
*file*: a stale `s_cacheOnlyRange` could write a 150 km map into `/mp/r50`
for good, and a logo whose decode failed was stored as a white chip for
good. `/mp/r<km>` now ends in a 24-byte trailer (recipe, range, lat/lon,
CRC-32), written in the same pass as the pixels, so it costs no extra
write. Until logos went RAM only (rule 22), each `/lg/<ICAO>` began with
an 8-byte header written the same way. A file
that fails its check is **ignored, not deleted**: a delete is a flash write,
and the refetch overwrites it in place anyway. `/rt/tbl` was re-validated
record by record at load instead, until routes went RAM only too. A v7.2.x map (no trailer) and a file
whose trailer names an OLDER recipe are **not shown and not deleted**
(`mapCacheClassify` returns `MAPC_REJECT`; v7.3.0 dropped the earlier
"kept and shown until replaced" path): the boot load closes the file
unread, so an upgrade boot writes nothing to flash (R2-C1), and the next
fetch of that range overwrites it in place. Rc1 wiped them at boot
instead -- four FAT updates and a re-key for no safety the trailer did not
already give.

### 38. Format the cache partition only when it is erased

**(v7.3) Format the cache partition only when it is erased, and decide
before the first mount.** `FFat.begin(true)` formats on `FR_NO_FILESYSTEM` or
`FR_INT_ERR`, and a virgin partition, a damaged boot sector and a transient
fault all produce those, so one bad mount could wipe every cache. The raw
bytes can tell them apart, but only before mounting, because wear levelling
writes its state sectors on mount. `net/fscache.cpp` reads the partition's
first 4 KB and last 12 KB once per boot: erased means first boot, so format;
anything else mounts without format, and a failure leaves the caches off for
that boot. The cost is that a corrupted partition stays unmounted until it
is erased by hand (`firmware/BUILD.md` §E).

### 39. Stop a connect attempt before scanning

**(v7.3) Stop a connect attempt before scanning.** One wrong Wi-Fi
password on a freshly erased panel and RESCAN never listed a network again
until a power cycle. The core's station auto-reconnects by default
(`STA.cpp:239`) and counts a 4-way handshake timeout, which is what a wrong
WPA2 password produces, as reconnectable (`STA.cpp:71`, `:164`), so it
retries forever. `esp_wifi_scan_start()` refuses while the station is
connecting (`ESP_ERR_WIFI_STATE`, `esp_wifi.h:522`), `scanNetworks()`
returns `WIFI_SCAN_FAILED`, which v7.2.6 ignored, and `scanComplete()`
reports FAILED. `logic/wifi_flow` now stops a station that is not connected
(auto-reconnect off, then `disconnect(false, false)`, which erases nothing)
**before** every scan, retries a refused scan `AR_WIFI_SCAN_TRIES` times at
`AR_WIFI_SCAN_RETRY_MS`, and resumes the stored network when the screen is
left without a new connect. Without that last step, a router that was down
while you looked at the list would leave the panel offline until a reboot.
A connect still in flight when the screen is left is abandoned and the
stored network resumed too: left running, its timeout stopped the station
with auto-reconnect off and nothing ever restarted it (review S-M1). And
"connected" during an attempt means associated with the PICKED SSID
(`WiFi.SSID()`, the AP record), not `WL_CONNECTED`, which can still be the
old link's for a moment after `begin()` (review S-L3).
**A call that can answer "refused" is not fire-and-forget.**

### 40. Every way off a screen goes through one gate

**(v7.3) Every way off a screen goes through one gate.** v7.2.6's Wi-Fi
setup had three exits nobody had listed: the text keyboard's lower-left key
(`LV_SYMBOL_KEYBOARD`, which LVGL sends as `LV_EVENT_CANCEL`) and the
editor's close button both went to settings, and the list's close went to
the main screen. Nothing ever asked for a location either, so an erased
panel could be "set up" with the radar at 0,0. The first run now lists
every exit in `logic/first_run`, and `uiShow()` refuses every screen but
the three the steps use (Wi-Fi, location, the text editor) while a step is
active: an allowlist, so a screen added later is refused without anyone
remembering to list it. Every event also names the step that raised it,
and one from a step no longer showing is ignored (a Wi-Fi connect that
completed after NEXT used to push the location step on). An LVGL keyboard carries
its own close and OK keys: wire them, or they are exits (or dead keys --
the coordinate keypad's did nothing at all).

### 41. adsb.lol answers HTTP/1.0 with 426, and `getStream()` does not de-chunk

**(v7.3) adsb.lol answers HTTP/1.0 with 426, and `HTTPClient::getStream()`
does not de-chunk.** The cloud fallback asked in HTTP/1.0 so a body could
never be chunked; adsb.lol refuses that with `426 Upgrade Required`, so the
fallback never worked, and because `g_feedIsLocal` flips only on a good
apply it retried with a full TLS handshake every 2 s (HIL 15/22). It now
asks in HTTP/1.1 with `Connection: close` and `Accept-Encoding: identity`,
and reads through `net/http_body_client.h`: `getStream()` is the raw
socket (HTTPClient.cpp:836; only `writeToStream`/`getString` de-chunk,
:885), so the decoder (`logic/http_body`, strict and bounded) sits before
`DeadlineStream`, and the deadlines and byte cap count decoded bytes. A
200 with a framing we do not read (a content coding, another transfer
coding, both length and chunked) is refused unread. A failed cloud attempt
backs off from `AR_POLL_CLOUD_MS` to `AR_CLOUD_BACKOFF_CAP_MS`
(`logic/cloud_gate`) while the feeder is still tried on every poll. Two
traps in the core: `addHeader()` silently drops `User-Agent`,
`Connection` and `Accept-Encoding` (:994) -- use the setters -- and
`useHTTP10(false)` turns keep-alive back on (`_reuse = !useHTTP10`, :489),
so `setReuse(false)` must come after it. Routes, weather, logos and ISS
still speak HTTP/1.0; their hosts accept it today, and Open-Meteo chunks
its HTTP/1.1 replies, so moving any of them needs this reader first.
**Round 2.** (a) A reset is not a licence to retry. The backoff's
exponent is forgotten when the local feeder answers with a body, on
`feederKick()` (its sequence travels in `FeederJob`) and while Wi-Fi is
down. But no cloud attempt starts less than `AR_CLOUD_MIN_GAP_MS` after
the end of a failed one, whatever reset in between. Without that floor, a
feeder answering every other poll brought a handshake back every 4 s.
The pass itself is `cloudPassPlan()`, so the reset cannot drift out of the
path that a host test covers. (b) `DeadlineStream` bounds only a body. The
status line and headers are HTTPClient's: no total deadline, and an
unbounded `readStringUntil`. The cloud request therefore reads through
`net/deadline_client.h`, a subclass of the TLS client. HTTPClient's reads
are virtual calls through `NetworkClient*`, so no core patch is needed.
The deadline is armed when the virtual `connect(host, port, timeout)`
succeeds, not at the GET. DNS, TCP (5 s) and the handshake (10 s here;
the core's default is 120 s) have their own bounds, so the budget is all
the response's. Its header values are read with their `String` lengths,
because an embedded NUL would cut `c_str()` short ("42\0x" reads as 42).
The query is built, and refused if need be, before the TLS slot is
taken. The other fetches are a v7.4 item. (c) Every failed attempt is
`airradar_cloud_failures_total` with a reason, counted in
`cloudGateResult()` and nowhere else. A cloud body that does not parse
is counted there, never in `airradar_feed_parse_failures`, which stays the
local feeder's. (d) Rule 5 applies to what goes on the wire: `addHeader()`
used to drop the User-Agent, so adsb.lol now receives one for the first
time. It is `AR_USER_AGENT`, the public project name, version and
repository URL, which CARTO and Esri already receive. It carries nothing
about the device, the network or the owner.

### 42. A raw lwIP call needs the TCPIP core lock

**(v7.3) A raw lwIP call needs the TCPIP core lock, and the core makes one
without it.** RC5, first install: a wrong network, then the right one, and
`[net] reconnected (#1)` was followed by `assert failed: udp_remove ...
udp.c:1199 (Required to lock TCPIP core functionality!)` and
`RTC_SW_CPU_RST`. Decoded against the RC5 ELF, the backtrace runs from the
feeder's `tryLocalUrl` through HTTPClient into
`NetworkManager::hostByName()`, `dns_clear_cache()`, `dns_call_found()`
and `udp_remove()`. arduino-esp32 3.3.10 keeps the last IPv4/IPv6 state in
two statics inside `hostByName()` and, when it changes, clears lwIP's DNS
cache from whichever task is resolving, with no `LOCK_TCPIP_CORE()`
(`NetworkManager.cpp:80-86`). A lookup still in flight then has its UDP
pcb freed off the lwIP thread, and the prebuilt libraries have
`CONFIG_LWIP_TCPIP_CORE_LOCKING` and `CONFIG_LWIP_CHECK_THREAD_SAFETY` on.
Every disconnect clears `hasIP()`, so every rejoin arms it, and a hostname
that never answers over unicast DNS (`adsb.local`, the default feeder)
keeps a lookup in flight. v7.2.6 had it too; the 24 h soak never rejoined.
`build_opt.h` now carries `-Ddns_clear_cache=ar_dns_clear_cache_locked`.
The Network library is compiled from source with the sketch and reads
`build_opt.h` like it, so that one call lands in `net/dns_lock.cpp`, which
takes the lock unless the caller already holds it (`logic/core_lock`: the
lock is a plain mutex, and taking it twice hangs the task) and then calls
lwIP's. A linker `--wrap` would do the same, but the core's link step takes
no flags from the sketch, so the IDE could never carry it. The port's
behaviour (the holder query is true before the lwIP thread exists; the
lock is not recursive) was read from the shipped `liblwip.a`, not assumed.
**A `build_opt.h` change is invisible to an existing build folder.** It
reaches the compiler as `@build_opt.h`, which is never a dependency:
arduino-cli 1.5.1 rebuilt **0 of 335** library objects, and not even
`dns_lock.cpp`, when only `build_opt.h` changed, so a reused folder links
the old `hostByName()` while every compile-time check in `dns_lock.cpp`
passes (they see only that file, and only in a clean build). The IDE has
no clean at all. So every documented build is `--clean`, and the only
proof of what was linked is `tests/release/dns-clear-locked.sh` on the
ELF, which `release-build.sh` runs and `firmware/BUILD.md` chains before
every upload. Reading the disassembly, it requires the four port
functions, `ar_dns_clear_cache_bare()` and the wrapper to be
**straight-line** (their decode tiles their `nm -S` size, allowlisted
instructions only, no branch), so each has one path. On that path each
must make exactly its calls: the port's lock and query calls, then
`coreLockRun(ar_core_lock_ops, ...)` for the wrapper and
`dns_clear_cache()` for the helper.
It scans the whole image, not the listing, for any call or jump encoding,
and any stored address, that reaches the helper or `dns_clear_cache()`.
That byte scan also finds patterns made of parts of real instructions
(rc8r4 stopped on one in LVGL; about one build in seven did). One is
ignored, and counted, only when it lies inside an instruction that a
recursive-descent decode reaches from a function entry or a C++ landing
pad and that objdump lists the same way (`tests/release/xtensa_stream.py`,
`eh_frame.py`), and no word stored in the image, outside the stream's
own instruction bytes, points into the middle of that straight run.
Exception tables the parser cannot read, or an image with no
`__eh_frame` symbol, mean nothing is ignored. objdump's listing alone is
no evidence: it loses sync after every alignment pad, so a real call at
a branch target reads as mid-instruction there. The decode rests on one
assumption it does not prove: an instruction that can fall through, a
call included, is followed by an instruction. Data straight after a
call that never returns breaks it, and a real call there reached by no
recorded path (no landing pad, and no stored word outside the stream's
own instruction bytes; an inline table inside the function is decoded as
code, so it cannot veto) would be ignored; hand-written assembly is the
only realistic source. Anything not shown to be a coincidence (literal
pools, code reached only by a jump table) still fails, about once in
35-50 builds. The FAIL line names the nearest stream start: decode from
there, not from the whole listing, and never edit the check.
The straight-line rule exists because listing calls was not enough: the
round-2 re-check built a lock taken on alternate calls, and an unlocked
else-branch that objdump never printed (it lost sync after an alignment
pad). Both passed. The counters therefore live in `ar_dns_note_clear()`,
outside the glue, and `retw` is allowed only as the last instruction.
`tests/release/test_dns_clear_locked.sh` rebuilds the real sketch with
every source mutant in `tests/release/dns_clear_mutants.py` (both
reviews' and the builder's) plus a reproduced stale Network object.
Every one must fail, and the real build must pass. Run it after touching
any of this. The check does not read `coreLockRun()`, which has real
control flow: the host suite tests that, and `release-build.sh` runs
the host suite and refuses to release if it fails.
**What it cannot see statically:** an address computed at run time, or a
call into the middle of a function. Both need code written to defeat the
check, and review is the guard there.
`/metrics` counts the clears (`airradar_dns_cache_clears_total`) and
those that met a lookup in flight (`..._pending_total`). That second
count is an indicator for HIL item 28, not a bound: a counted lookup may
be past its DNS stage, and lookups outside the Network library, such as
SNTP, esp-mqtt or a prebuilt archive, are not counted.
Once weather has arrived with zero clears counted,
`airradar_dns_redirect_missing` and a serial `[dns] WARNING` flag a stale
build. That needs a hostname lookup, so it is silent with weather off.
If lwIP is ever built from source, the `-D` would rename lwIP's own
definition too.
**A raw lwIP call (anything that is not the `lwip_*` socket or `netconn_*`
API) from a task goes through `LOCK_TCPIP_CORE()`, and a core bump
re-reads `hostByName()`.**

### 43. The core stops reconnecting after some disconnects, so the app rejoins on its own

**(v7.3) The core stops reconnecting after some disconnects, so the app
rejoins on its own.** RC6, HIL 28 (B): the owner restarted the router
several times; after one drop (`[dns] cache cleared ... (#4)` at 21:14:39,
seven seconds after `[net] reconnected (#3)`) the console went silent and
the panel stayed offline for 4.5 min with the router long back, the clock
ticking and every screen working, until the stored network was re-selected
by hand. Everything network-side waits on `g_wifiUp`, so nothing said so.
arduino-esp32 3.3.10 reconnects only for the reasons
`_is_staReconnectableReason()` lists (`STA.cpp:66-92`, applied at
`:164`); after the first disconnect since boot, any other reason ends
reconnection for good. `AUTH_FAIL` (202) is not on the list, and a router
mid-boot can beacon before its authenticator answers. That cause is
**probable, not measured**: the release build printed no reason. The app
had no rejoin of its own, and a boot whose 15 s connect failed printed
"offline until provisioned" and meant it -- the power-cut case, where the
router comes up after the panel. A boot without Wi-Fi also never started
the web console, MQTT or NTP, even once the station came up by itself.
Now:
- **Instrument first (rule 21).** `net/wifi_link.cpp` hooks
  `STA_DISCONNECTED`. The callback runs in the Network event task, so it
  only stores the reason into a small ring and atomics; loop() prints
  `[net] disconnected (reason N NAME)` per event, with the core's own
  names. `/metrics` has `airradar_wifi_disconnects_total`,
  `..._last_disconnect_reason` and `..._rejoin_attempts_total`. HIL 30
  records every reason, which is what will confirm or replace the cause.
- **Rejoin on a backoff, without a config write.** `logic/wifi_rejoin`
  decides; `net/wifi_link.cpp` executes. `WiFi.begin()` always calls
  `esp_wifi_set_config()`, which with `WiFi.persistent` on (the core's
  default) may be an NVS write -- a whole-screen shake (rule 22) per
  attempt -- so when the core's config already holds the stored network
  (`wifiCoreConfigMatches()`, true after the boot's `begin()`, the Wi-Fi
  screen's resume or a commit) the rejoin is `WiFi.reconnect()`:
  `esp_wifi_connect()` alone (`STA.cpp:572-577`), no config write, no
  static-IP rewrite, nothing erased. `begin()` is only the fallback for a
  core holding something else, and re-applies the static IP the **boot**
  applied, never a `g_set.net*` edit still waiting for its reboot. Each
  attempt's line says which path ran (`via connect`, `via begin`). The
  first attempt is `AR_WIFI_REJOIN_FIRST_MS` (30 s) after the drop or the
  failed boot connect, then 60, 120, and `AR_WIFI_REJOIN_CAP_MS` (180 s)
  for good, forgotten on connect. It is time-based on purpose, not "the
  core has gone quiet": waiting for the core to stop retrying would make
  the fix depend on a cause nobody has measured.
- **It stays out of the station's other owners' way.** Never with no
  stored SSID. Never `begin()` while associated: `STAClass::connect(ssid,
  ...)` on an associated station first calls `disconnect(true, ...)`,
  which erases the core's config (an NVS write, rule 22) before writing
  it again. An association with no address (DHCP not up yet, a lost
  lease) is the core's to finish -- but only for
  `AR_WIFI_REJOIN_ASSOC_CEIL_MS` (180 s) of unbroken association; after
  that `WRJ_RECONNECT` drops it with `WiFi.reconnect()` (`via
  reassociate`). That drop ends the association, so the next one starts
  its own ceiling: one reassociate **180 s after each association**,
  flat, never the backoff's 60/120 (round 2's docs said otherwise, and
  its test held the station associated through its own reconnect, which
  the device cannot do -- model what the call does, not what is
  convenient). The logic ends the association at the reassociate
  itself rather than waiting for a pass to see the drop, which a long
  stall can hide. The link coming up ends an association too. Round 1 held
  there with no ceiling, which is the same "offline for good" in
  another shape. Never
  while the Wi-Fi screen owns the station (`wifiFlowOwnsStation()`: a scan
  or connect in flight, its list up, or its own editor up), and that
  screen is also the first run's Wi-Fi step. A hold restarts the wait at
  30 s, so the screen's own resume of the stored network is never
  overtaken. The web console needs no guard: `handleWifi`, `/net` and
  `/forget` store and reboot inside the same loop pass.
- **Services start at the first link, not only at boot.**
  `svc/net_services` is the one list (NTP, web and mDNS, MQTT, the map,
  weather and feeder kicks) and the one flag: setup(), loop()'s first
  link and the Wi-Fi screen's commit all call it, so nothing runs twice.
Nothing in the rejoin writes `g_set` or NVS. `WiFi.persistent(false)`
would remove the core's own NVS writes too (item 27's open question),
but it changes every connect path, not just this one, and stays a v7.4
item. Rule 2 is unchanged: the loop's transition
into CONNECTED re-applies `setSleep(false)` whoever reconnected.
**A station that has dropped is the app's to bring back; never trust the
core to keep trying.**

### 44. The internal-heap trap is release code

**(v7.3) The internal-heap trap is release code, and its hook runs where
nothing else may.** RC7's 24 h soak: `airradar_heap_min` fell from 26,344
to 744 B between two 2 s samples and nothing could say what held ~151 KB
of internal RAM at that instant (and `heap_min` is a *sum of per-heap
minimums reached at different times*, so it can even understate the real
low). A bench build would not do: the event takes a day to arrive, so the
probe has to ship. `svc/heaptrap` runs three, with the decisions and the
text in `logic/heap_trap` (host-tested, rule 18 metrics at one site each):
- **The failed-alloc hook** (`heap_caps_register_failed_alloc_callback`,
  first line after `Serial.begin`) runs inside `heap_caps_*` in *the
  failing task* -- Wi-Fi, lwIP, mbedTLS -- or in an ISR, maybe with the
  flash cache off. So: IRAM code calling only IRAM/ROM, touching only an
  internal `.bss` ring under `portENTER_CRITICAL_SAFE`; no allocation,
  print, LVGL or `String`; and **no string literal**, because a literal is
  flash rodata (`"isr"` and `"?"` are written byte by byte). It reads
  **one** heap value, the O(1) free size (a flash function, so only in a
  task with `spi_flash_cache_enabled()` and only while the ring has
  room) -- **never the largest block, which walks every block under the
  heap lock once per failure, inside the failing task**. A record it
  could not read says so (`free not read in an ISR / with the cache off
  / (ring full)`), never a fabricated 0. It keeps five caller PCs from
  `esp_backtrace_get_next_frame` (IRAM; resolve with addr2line). **Its
  first act is to measure the failing task's stack** (the SP register
  against `pxTaskGetStackStart`, both IRAM), because everything after
  runs there: under 512 B left it reads free but no callers (`callers
  not read: stack low`), under 256 B it reads nothing at all (`free not
  read: stack low`), since even the free read is a call chain. Only a
  `loopTask` unwind is proven on the bench; one from Wi-Fi or mbedTLS is
  proven in the field or not at all (HIL 32 b). The
  function-name pointer is kept only if `esp_ptr_in_drom()`.
  `tests/release/heaptrap-iram.sh` proves all of this on the linked ELF
  -- the registered address, the callees three levels down, every
  literal, the ring in internal DRAM -- and `test_heaptrap_iram.sh`
  shows it failing on each fault it claims to catch.
- **The dip sampler** ("heaptrap", core 1, priority 2, 3 KB internal
  stack) polls free internal RAM every 1 ms and keeps, in PSRAM, what a
  snapshot needs to *attribute* the RAM, not just list who was alive
  (review round 1, H2): the last 128 ms and 2 s of free, an event log of
  every network task start/end, TLS grant/release and web handler it
  saw, a fixed table of each kind's **last start and end** (the ring
  fills with feeder polls and web watchers in seconds, which would
  scroll away the ISS start before a route handshake -- the one overlap
  the trap exists to name), and each TLS session's lowest free (printed
  when under 20 KB).
  It is the log's only writer, so no lock and no change to the network
  tasks; anything shorter than 1 ms is missed. Below 16 KB it captures
  `heap_caps_get_info` (blocks used and free, bytes allocated, largest),
  the TLS holder **and how long it has held** (copied at the grant in
  `state.cpp`, so a handle is never dereferenced after its task is
  gone), loop's stage, the web route **by id** (a fixed literal path,
  never the URI), the history and the table; only an episode's first
  capture (and a new-minimum capture) takes the two walks under a lock,
  the task list (`uxTaskGetSystemState`, kernel lock) and
  `heap_caps_get_info` (heap lock), and every capture prints its own
  cost in us. So the captures nearest the bottom carry **no block
  counts**: the block structure is the edge's (about 16 KB), and the
  bottom is read from the history. Once, at the first idle moment (no
  network task, no TLS holder) from ten minutes after boot -- or at
  fifteen regardless, marked `not idle` -- loop() prints a `[heap]
  baseline` (free, largest, blocks used and free, busy, TLS holder) for
  the edge's counts to be read against. The history is counted in samples and printed with the
  time they actually spanned, because a late tick stretches it. Re-arm at
  threshold + 4 KB. PSRAM is safe here because **no ordinary task runs
  while the cache is off** (the flash op suspends its own core's
  scheduler and parks the other in IRAM). The sampler is therefore
  paused for every flash write (rule 22), but so is every task that
  could allocate: only an ISR can move the heap meanwhile, and a dip
  that outlasts the write is seen at the first sample after it. The
  hook is not ordinary and must never touch PSRAM.
- **loop() is the only printer, and it never blocks.** Every line goes
  through a host-tested gate: at most 2 a pass and 40 a second, each
  written only when `Serial.availableForWrite()` can take it whole (or
  no host is connected, where the CDC write discards) -- asked at most
  once a pass, only for a line the budgets would let out, and not again
  after a "no room" for 50 ms (or twice the probe's own time, if longer)
  from when the probe *returned*, since the slow probe is the one being
  rested; each line written is charged its 8-byte
  ring header and alignment as well as its bytes; a line refused
  for 2 s is dropped and counted. A snapshot goes out a line or two a
  pass and its slot is handed back after its last line. **The hand-over
  is rings, not single slots** (`logic/heap_trap_q`): RC8's soak lost the
  third of three dips 330 ms apart in one TLS session because the one
  snapshot slot still held the second's capture while loop() printed it
  (HIL 32 b, `heaptrap_overflow_total` 2). Eight captures (PSRAM), eight
  end records and four TLS-session records can now wait at once. Every
  record is numbered from one counter as it is published, and loop()
  considers only records numbered below the count it read *before*
  scanning the rings (a record published mid-scan may have an older one
  in a ring already passed), then prints the oldest first and one whole
  record at a time, so captures come out in the order taken and an end
  record never before its own captures. **The first capture of each of
  four episodes in a row is guaranteed, however deep the earlier ones
  went:** a deeper or a new-minimum capture takes only a *spare* slot,
  one beyond those held for the edges still to come (four, less the
  edges already waiting). Holding a single slot was not enough -- one
  deep episode took three and the third and fourth episodes of the burst
  had none (review round 1, M-1). A record that must be kept (an edge,
  an end, a min capture, a session) and finds no slot is counted in
  `heaptrap_overflow_total`, never dropped silently. A deeper capture is
  optional, so one the spares cannot cover is **not** an overflow: it is
  counted in `heaptrap_deeper_skipped_total` and on the episode's end
  line (`; N deeper captures skipped`), and the end record's history
  still covers the bottom. So **overflow 0 means every edge, end, min
  capture, session record, failure record and console line was kept --
  not that every deeper capture was**; read the skip counter beside it.
  Eight waiting captures and their ends are about 340 lines: about 8.5 s
  at 40 a second, still two a pass, so the gate's no-stall property is
  unchanged. **Never
  `Serial.printf()` near the floor: it mallocs for any line over 64
  bytes.** Residual: `availableForWrite()` takes the CDC TX lock (100 ms
  timeout), so it can wait behind *another* task's blocked print.
  `[heap] new min` below 20 KB carries the sampler's own lowest sample
  (if that never went under 16 KB, the dip was shorter than 1 ms:
  `airradar_heap_unseen_lows_total`) and asks for one capture, so a
  short dip still gets a task list. A lower minimum arriving while that
  line waits replaces its values and the capture it announced survives;
  its largest block is not re-read (a heap walk) and prints `n/a`
  rather than a value from another moment. The `dip over` record carries the
  history too, so the bottom and the rise are on the console.
The thresholds are derived in `config.h` from the trap's own measured
cost (about 5.1 KB internal, 4.8 KB before the hand-over rings: it moves
RC7's normal 26-27 KB lows to about 22 KB).
Rejected: `heap_caps_monitor_local_minimum_free_size_start()` (it
repurposes the very minimum `airradar_heap_min` reads) and `lwip_fcntl`
for socket counts (it takes the core lock). The socket count reads
`lwip_socket_dbg_get_socket()`, straight-line address arithmetic over a
static table (disassembled from the shipped `liblwip.a`) plus one aligned
load per slot: a read, not a raw lwIP call in rule 42's sense. The bench
self-test (`-DAR_HEAPTRAP_SELFTEST`) drives the heap to the floor on
purpose and must never ship (`#if AR_HEAPTRAP_SELFTEST`, default 0):
`tools/release-build.sh` refuses a `build_opt.h` that sets it or
`AR_DIAG`, and runs `tests/release/release-elf-gates.sh` -- the
no-diag check (the tag, `selfTestRun`/`selfTestLoop`, and the trap's
metric present), the IRAM check, the OTA rollback hook and rule 45's
network-task flash check -- on every release ELF. A probe that only runs on the
bench cannot catch a fault that takes a day to arrive.

### 45. Network task stacks stay in internal RAM

**(v7.3) Network task stacks stay in internal RAM. PSRAM stacks saved
12.8 K a task and wiggled the whole screen.** The RC8 heap-dip diagnostic
walked its deepest internal drop: 106,148 B below the idle baseline, with
the feeder, a route TLS session and the ISS task alive together. The three
12,800 B task stacks were 36% of it, and the route's two 17,408 B mbedTLS
records were 33%. RC9 moved all six network stacks to PSRAM
(`xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)`) and capped
the tasks at two.
- **What it bought, measured (HIL 33(a)).** No 12,800 B block in any
  record, and 13.0 K less internal heap per live task: route alone 68.2 K
  → 55.2 K median, feeder + route 83.0 K → 56.7 K.
- **What it cost (HIL 33(b) and a blind A/B).** The owner saw the whole
  screen wiggle ("everything": map, cards, text) in both of RC9's 10 min
  cloud-feed sessions, 12 events in the first and 4 seen while on a call
  in the second, and never in RC8's two, one of them watched throughout.
  The verdict was given before the images were revealed. Neither image
  had rule 23's 0 px stall, and RC8 repainted *more* (171 stalls, 61 at
  75 ms or more, against RC9's 103 and 10), so it was not repaint load.
- **The cause is inferred, not proved.** The stacks were the only RC9
  change on the MSPI bus, and mbedTLS handshakes are stack-heavy, so the
  likely story is that stack traffic competed with the panel DMA: rules
  2, 8, 22 and 23 again, from a direction none of them named. But it is
  elimination over two sessions against two, and RC9 also changed spawn
  timing (the cap, deferral, the reaper), the header deadlines and the
  weather retry, all of which RC10 keeps. RC10's own HIL 33(b) is the
  test. If RC10 still wiggles on the cloud feed, the stacks are
  exonerated, this rule's revert stays (it costs nothing but RAM), and
  the kept RC9 changes become the suspects, one at a time.
- **So:** every network task is created by `netSpawn()`
  (`net/net_tasks.cpp`) with `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`, the
  same 12,800 B stack and 368 B TCB that RC8's plain create made, and
  there is no fallback to other memory. Caps without `MALLOC_CAP_INTERNAL`
  (`MALLOC_CAP_8BIT` alone, or 0) would let `heap_caps_malloc()` pick
  PSRAM, so the caps must be exactly that word. It was reverted, not
  tuned, by a rule written before the test: no partial PSRAM, no smaller
  PSRAM stacks, no PSRAM only for non-TLS tasks. Those are v7.4 notes in
  `docs/ROADMAP.md`, with what each would have to show first.
- **What is kept:** the two-task cap and its fairness, the parked-task
  reaper, the TLS handshake and header deadlines, and their metrics. The
  cap removes RC8's three-task overlaps, which were never its deepest
  dips: those had one task alive and a sub-10 ms cliff of 49-76 K inside
  the TLS session, in about 1% of sessions. The cap does not touch that,
  so the 24 h `heap_min` is expected to stay RC8-like. It is reported
  beside RC8's, not judged: RC10 ships on hard lines (no failed
  allocation, reboot or stuck task; HIL 33(c), owner decision
  2026-11-24), and the 30,000 B floor waits for the v7.4 cliff work
  (`docs/ROADMAP.md`).
- **Proved twice.** `tests/host/test_net_stack.cpp` reads `net_tasks.cpp`:
  one create call, its caps exactly those two terms, and no other
  `MALLOC_CAP_` name in its code. `tests/release/net-task-flash.sh`
  reads the caps word `netSpawn()` stores to the 8th argument's stack
  slot (`a1+4` under `call8`) in the release ELF and fails unless every
  create passes 0x804, proved from straight-line code. On RC9 it fails
  with `stack caps 0x404 (MALLOC_CAP_SPIRAM set)`.
- **No flash from a task, still.** It was this rule's PSRAM reason (a
  cache-off window cannot reach a PSRAM stack), which no longer applies.
  It stands on the threading contract instead: loop() owns NVS and the
  filesystem, and rule 22's flash writes go through loop()'s gate. So the
  ELF gate stays blocking. From each entry in `ar_net_task_entries` it
  walks direct calls, loaded function addresses, loaded vtables and
  callback tables, about 1,800 functions per entry, and fails on a flash,
  filesystem or NVS name. It reads only the instructions that the
  recursive-descent stream proves reachable. objdump's linear sweep also
  decodes literal pools, and its first run "found" `netCapAsk()` jumping
  into `handleRoot()`. Every `jx` in a closure is resolved: a jump table's
  targets become stream roots until nothing new appears, and a `jx` it
  cannot resolve fails the check (review round 1, H1). ROM functions are
  judged by every name nm gives their address, and also by a pattern
  (`spi|flash|cache|mmu|efuse|opi|dfu|secure_boot`): a ROM name that
  matches must be reviewed by name (rounds 2 and 3). Raw path-based file
  calls and the whole `esp_vfs_` family are forbidden, except, each with
  a printed reason, the socket `select` pair, the fd-based
  `esp_vfs_write`/`read`/`close`/`lseek`/`fstat`/`fcntl_r` (newlib's
  `_write_r` and friends under their IDF names), and the ROM's
  `Cache_Suspend_DCache_Autoload` and its line-level neighbours. stdio's
  flush-all is forbidden in a task, and the `stdio-redirect` policy rule
  keeps every stream on the console (round 3, R3-2).
  `test_net_task_flash.sh` shows the gate failing on twenty-seven planted
  faults and a skewed name list, five of them the stack caps (PSRAM,
  8BIT alone, an internal create falling back to PSRAM, a caps word
  that is not a constant, and a second create through a pointer the
  check cannot resolve). Every reference to the create inside
  `netSpawn()` (a call, a jump, a loaded address) must be a call whose
  caps were proved, and a `callx` there whose target is not a proved
  function fails the check (RC10 review round 1, L-1).
- **What the check cannot see.** A virtual call on an object built
  outside the closure (`Serial`, the `WiFi` singleton), any callback
  registered by loop() and called from a task, a function pointer two
  data levels down, a computed address, or a caps word stored through a
  register other than `a1` (a copy of the stack pointer, RC10 review
  I-1). Each entry's run prints how many `callx`
  sites in its closure call a register no `l32r` loaded with a function,
  so a change in that number shows in review (round 2, R2-4).
- **A task never deletes itself.** `vTaskDeleteWithCaps(NULL)` would
  create a helper task, on an internal stack, to free the memory. Instead
  the task finishes its scoped work (rule 17 still applies), clears its
  busy flag, sets its park flag and suspends itself for good
  (`netTaskPark()`).
- **The reaper.** Once a pass, loop()'s `netReapLoop()` deletes a parked
  task only when its park flag is set *and* `eTaskGetState()` returns
  `eSuspended`, read in that order (`logic/net_reap`, host-tested).
  `eTaskGetState` takes the kernel lock and first compares the handle
  with both cores' current task, so `eSuspended` means the task is not
  running anywhere. Nothing ever resumes a parked task, so that cannot
  change before the delete. A task still unparked after 5 minutes (the
  map: `AR_NET_MAP_STUCK_MS`, above its 4-minute whole-mosaic deadline)
  is reported (`airradar_net_task_stuck_total`, and the gauge
  `airradar_net_tasks_stuck` while it lasts) and never deleted.
- **A stuck task releases the slot** (review round 1, security M3). Once
  reported it no longer counts against the cap, so the other optional
  kinds run beside it and it blocks only its own kind, as before the
  cap. At most one stuck task is relieved at a time. The worst case is
  the feeder, one live optional task and one stuck one: one extra
  12,800 B internal stack and one 368 B TCB. Relief frees a cap slot,
  never the TLS slot: a stuck TLS task still holds the single session,
  so only the plain-HTTP ISS task gets anywhere beside it, and taking
  the slot from a task that may still be inside its session would be
  concurrent TLS. With two stuck kinds the lowest is relieved, so relief
  can move to a lower kind that sticks later (round 2, R2-3). Every fetch but the local
  feeder's is bounded so that this stays rare: a 10 s TLS handshake
  (`AR_TLS_HANDSHAKE_S`, not the core's 120 s) and a header deadline
  (`DeadlineClient<>`, `AR_FETCH_HEAD_MS`).
- **The cap.** At most the feeder plus one other network task are alive
  (`logic/net_cap`). The cap is asked in loop context, before
  `tlsGateOpen()`, and `netSpawn()` checks it again itself. A parked
  task holds its kind's slot until it is reaped. The feeder is never
  deferred. A deferred fetch marks nothing
  tried and asks again: wx, ISS and logos on the next pass, routes and
  the map after `AR_NET_DEFER_RETRY_MS`.
- **Fairness.** The free slot goes to the oldest live want, whoever asks
  first, so ISS every 15 s cannot starve routes. Each deferred spawn
  counts once in `airradar_net_spawn_deferred_total`.
  `netSpawnAllowed()` reads `millis()` itself: when callers passed their
  own times, a want stamped after the asker read as 49 days old and lost
  its place (code review round 1, M1). `netReapLoop()` does too: given
  loop()'s `now`, a route spawned by a tap handler later in the same pass
  read as 49 days old, was reported stuck and relieved at once, and a
  third task could start beside it (round 2, N1). Every age in
  `logic/net_*` is a signed difference, and a negative one is not old. A kind that stops asking holds a
  free slot for up to `AR_NET_WANT_TTL_MS`, 3 s, then gives up its place.
- **Policy.** `tools/policy-check.sh` `net-task-owner` forbids
  `xTaskCreate*` and `vTaskDelete*` under `net/` outside `net_tasks.cpp`.
  `net-tls-bounds` requires every TLS client there to be a
  `DeadlineClient<>` that sets its handshake timeout. `stdio-redirect`
  forbids `freopen`, `esp_log_set_vprintf`, `dup2` and `fdopen` in any
  firmware source, so no log line from a task can be sent to a file.
  HIL 33.

### 46. The Wi-Fi RX pool is bounded at boot; nothing may re-initialise Wi-Fi

**(v7.3) The Wi-Fi RX pool is bounded at boot: 24 buffers of 1,600 B.
Nothing may re-initialise Wi-Fi.** Every received frame over 500 B holds
one dynamic RX buffer until lwIP frees its pbuf. The core initialises the
driver with 32 of them and CSI on, which makes each 2,212 B (2,432 B in the
heap with header and poisoning). So one burst of frames queued for `tiT`
(mDNS chatter, or a server's window behind it) could take about 78 K of
internal RAM in under 10 ms. That is the most likely cause of the
TLS-session cliff that survived the cap of rule 45 (1 in about 360 cloud
sessions, with free down to 1,340 B), but it is not proved. A bench
diagnostic's `heap_caps_walk` identified the 2,432 B blocks as these
buffers, and walked one burst holding 31 of the 32 (75,392 B, plus two or
three small companions per frame). Every recorded cliff fits under the
pool's size. No walk was taken at the bottom of a cliff itself, so
whether a given cliff was such a burst, and whether its frames were mDNS,
is open.
- **How.** The core's `wifiLowLevelInit()` has no hook between
  `WIFI_INIT_CONFIG_DEFAULT()` and `esp_wifi_init()`, and `esp_wifi_init()`
  returns `ESP_OK` at once once the driver is up. So `wifiRxBoundInit()`
  (`net/wifi_rxbound`) initialises it first, before `uiFirstRunBegin()`.
  It copies the core's own five overrides (`AR_WIFI_ARD_*`) and changes
  two fields: `dynamic_rx_buf_num` (`AR_WIFI_DYN_RX_BUF`) and
  `csi_enable` (`AR_WIFI_CSI_ENABLE`). The core's later call changes
  nothing, and its events, netifs and storage run as before.
- **Why 24, not 16 (security review M-1).** The mDNS component queues
  every received packet with a zero timeout on an action queue of
  `CONFIG_MDNS_ACTION_QUEUE_LEN` (16). Each queued packet holds its RX
  buffer, and the queue drops the rest once full, so mDNS can pin at most
  about 18. Benign traffic alone held 11-13 at idle and up to 18 under
  load. With 16 buffers, a full queue (an announcement storm, or any LAN
  host flooding 224.0.0.251) took the whole pool and dropped every unicast
  frame. The pool must clear the queue plus `AR_WIFI_RX_HEADROOM`: 2 in
  mDNS's hand, a feeder window of 4 (`TCP_WND` / `TCP_MSS`) and the route
  socket's 1. `net/wifi_rxbound.cpp` static_asserts this against the real
  sdkconfig. Raising mDNS's priority was rejected: a flood would then
  starve every network task of CPU instead of buffers. At the full pool
  this costs about 44 K of heap (with companions), against about 80 K
  before.
- **A config field is not evidence.** The proof that the prebuilt 3.3.10
  libraries consume both fields is in their disassembly (the objects in
  `esp32s3-libs/3.3.10/lib`; `config.h` names each structure and the
  object it lives in):
  - `esf_buf_setup()` stores the count as the type-7 pool's limit, and
    `esf_buf_alloc_dynamic()` drops a frame at that limit;
  - `wDev_Rxbuf_Init()` sets 2,212 B only when CSI is on.
  The firmware reads those structures back at boot and on every
  `/metrics` scrape (`logic/wifi_rxpool`), and never after a failed boot
  init. `pTxRx` must also point at 4-aligned internal DRAM. The offsets
  are decoded, not declared, so they are pinned twice. First,
  `net/wifi_rxbound.cpp` refuses to build on any core but 3.3.10.
  Second, the release-ELF gate `wifi-driver-layout.sh` fails unless the
  four driver symbols have exactly the sizes in `config.h` and sit in
  DRAM; that catches a swapped libs package with the same version
  string. **On a core upgrade, decode them again**, and re-copy the
  core's overrides from its `WiFiGeneric.cpp`, before changing either
  pin.
- **What undoes it.** Anything that deinitialises the driver: a later
  re-init uses the core's 32 buffers and CSI on, silently. That covers
  `WiFi.mode(WIFI_OFF)` or `WIFI_MODE_NULL`, `WiFi.disconnect(true)`,
  `WiFi.enableSTA(false)` with no AP, and `esp_wifi_deinit()`. It also
  covers `WiFi.useStaticBuffers()` (which changes the TX buffering) and
  anything else calling `esp_wifi_init()` first. `tools/policy-check.sh`
  `wifi-no-deinit` forbids each of these in firmware code. If one gets
  through, `/metrics` reads `airradar_wifi_rx_bound 0` with
  `airradar_wifi_rx_state{state="dyn"} 1`.
- **The cost.** At the limit the driver drops the frame:
  - a group frame (mDNS) is simply lost;
  - a unicast TCP segment waits for lwIP's retransmit timeout, hundreds
    of ms to over 1 s.
  So the signature of a pool too small for the network, or of a flood,
  is slow fetches with `airradar_wifi_rx_full_total` rising steadily,
  not failures. CSI off is IDF's own default, and it costs nothing here:
  the app uses no CSI.
- **Measured on the bench** (two overnight runs on the local feed,
  `investigate-rx-blocks` §9 and §10):
  - **At 16 buffers:** about 100 dropped frames an hour and a sampler
    low of 42.5 K.
  - **At 24 buffers:** about 11 drops an hour, a sampler low of 46.2 K,
    a worst TLS-session swing of 96.8 K and `nomem` 0.
  - **At both sizes:** the pool never exceeded its cap, and there was no
    trap dip, disconnect or TLS shed. Every drop was a benign group
    burst, and benign bursts reach about 25-37 frames, more than the
    32-buffer walks had shown.
  - **Pool size** (§10.3): the floor is the 148.6 K baseline, less the
    worst non-RX session (94.1 K), less a full pool. † marks a projected
    drop rate.

  | Pool | Worst-case pool | Floor | Group drops | Unicast room beside mDNS's 18 |
  |---|---|---|---|---|
  | CSI on, 32 (RC10) | ~80 K | below 0 | | 14 |
  | CSI off, 16 | 29 K | 25 K | 100/h | 0 (M-1) |
  | **CSI off, 24** | **44 K** | **10 K** | **11/h** | **6** |
  | CSI off, 28 | 51 K | 3 K | ~4/h † | 10 |
  | CSI off, 32 | 59 K | below 0 | ~1/h † | 14 |

  The drops are free and the floor is not. If 6 spare buffers prove too
  few, bound what reaches mDNS; **do not grow the pool**. HIL 34 (c)
  carries the derived pass lines: `full_total` at most 100 in any hour,
  `at_limit` at most 1 s an hour, and `nomem` 0. They come from
  overnight local-feed data and are re-checked against the daytime
  cloud soak.
- **The flood test is approved and required** before the bound is
  claimed safe against a hostile LAN host (HIL 34 (h)). It runs three
  cases, each while a TLS session is active: an mDNS multicast flood,
  idle TCP connections to the web server that pin their window (the
  security review's R2-1), and both together. It uses an
  owner-controlled host, on the owner's own network only.
- **The pool's statistics** come from the heap trap's 1 ms sampler, their
  only writer: peak in use, milliseconds at the limit, and the driver's
  full and no-memory refusals, extended past their 16 bits and re-zeroed
  when a re-init resets them. loop() only reads them. HIL 34.

## Threading contract

The single rule that makes the rest safe, defined in `core/state.h`:

```
core 1  loop()  ──▶ LVGL · touch · g_tracks · NVS · MQTT
                     ▲
                     │ pending buffers, guarded by g_dataMux
                     │
core 0  tasks   ──▶ feeder · routes · weather · ISS · map tiles · logos
```

- **loop() owns all LVGL, all of `g_tracks`, and all NVS access.** No exceptions.
- Network runs as **short-lived tasks on core 0**. A task never reads `g_set`
  (String/double torn-read risk) — everything it needs is snapshotted into a job
  struct in loop context before the spawn.
- Tasks write only into `g_pending*` / `g_wx` / `g_iss` / `g_routeRes*` under
  `g_dataMux`, and always set the *ready flag last*.
- Each task has its own in-progress volatile flag, and its kind's slot in
  `net/net_tasks` stays taken until the task is reaped, so only one of its
  kind exists at a time.
- Tasks take a **12 KB internal stack** (`MALLOC_CAP_INTERNAL`, never
  PSRAM: rule 45) and are created only through `netSpawn()`. **Nothing a
  task runs may touch flash**: loop() owns NVS and the filesystem. In loop
  context, *before* spawning, ask `netSpawnAllowed()` (the two-task cap) and
  then `tlsGateOpen()`, or `netSpawnHeapOk()` for a task that needs no TLS
  slot; both count the new task's own stack — see rules 11 and 45. A deferral is not an answer. A
  task that never finishes keeps its kind's slot but, once reported stuck,
  no longer holds the cap's optional slot.
- A task ends by clearing its flag and calling `netTaskPark()`, which
  **never returns** — see rule 17, which is the most expensive lesson in this
  file. loop() deletes it with `vTaskDeleteWithCaps()` once it is provably
  suspended (`netReapLoop()`, rule 45). A task never calls `vTaskDelete`.
- One long-lived task is the exception: the heap trap's sampler (rule 44),
  core 1, priority 2, polling every 1 ms. It reads flags and heap counters,
  is the single writer of its PSRAM history and event log, writes only its
  own snapshot, episode-end and TLS-session slots (ready flag last,
  release/acquire), and never touches LVGL, `g_tracks`, `g_set` or NVS;
  loop() prints what it took, through the non-blocking gate.
  It also samples the Wi-Fi RX pool (rule 46): four aligned loads of driver
  memory the Wi-Fi task writes on core 0, into statistics it alone writes
  and loop() reads field by field.

## Architecture that matters when modifying

- **Rendering is event-driven.** There is no refresh loop. The RGB panel's DMA
  already consumes most PSRAM bandwidth, so never add per-frame animation
  without budgeting against it, and change-cache every dynamic write.
- **Track lifecycle:** fresh <20 s → solid glyph; 20–60 s → translucent, coasting
  on dead reckoning; >60 s → dropped.
- **Selection is by ICAO hex** (`g_selHex`), so it survives refreshes and clears
  only when the track drops. `tracksRebuildOrder()` maintains the distance-sorted
  index. The selected target is a must-have in the declutter pass, along
  with watchlist and emergency targets. Pass 0 places the must-haves in
  distance order, up to `LABEL_MAX` (8), before any other callsign, so a
  placed one claims its side before ordinary labels are tested. With more
  than 8 must-haves, the selected one can be left unplaced. Its glyph, ring
  and callsign are still drawn (`blipSetLabel` always shows a selected
  label), but on the right side with no edge or numeral test, so the
  callsign can be cut at the disc edge. It does not draw last: z-order is
  fixed at build (rule 19).
- **First run** (`ui/ui_firstrun.cpp`; every decision in `logic/first_run`).
  Wi-Fi → location → optional Web & API password → optional feeder URL → main,
  reusing the settings screens' own editors. `firstRunStart()` picks the step
  at boot from what is stored, so a configured device never enters it.
  `uiShow()` asks `uiFirstRunRefuses()` before every switch and refuses every
  screen but Wi-Fi, location and the text editor while a step is active: one
  gate, and an allowlist, so a close button or a screen added later cannot
  leak out of the sequence (rule 40). Close and the keyboard's close key go
  back one step; the optional steps have SKIP, and a blank entry is a skip,
  never a write (rule 14, `firstRunFieldSkips`). Every event names the step
  that raised it (`firstRunNextFrom`), and the sequence keeps the shape it
  started with (`firstRunLive`). The run ends once a network is STORED and a
  location is saved -- not "connected": a stored network that is down at boot
  must not trap the panel in setup. Nothing records that the optional steps
  were shown, so power lost after the location step ends the run at the next
  boot; both remain in settings.
- **Legend overlay** (`ui/ui_help.cpp`) — the `?` beside the gear. A legend, not
  a manual: it explains only what the display *encodes* (glyph colour and size,
  dimming, rings, dot states), never what it already labels. Built once at boot
  and hidden, so it costs nothing until shown. Its scrim is clickable both to
  dismiss and to stop taps falling through to the scope underneath.
- **Settings** (`ui/ui_settings.cpp` is the shell; groups in `ui_set_*.cpp`,
  editors in `ui_wifi`, `ui_textedit`, `ui_coords`, `ui_picker`). Four tabs
  on the title line, RADAR · DISPLAY · NETWORK · SYSTEM, each a page of two
  cards that never scrolls. All four pages are built at boot. `navShow()`
  only flips the HIDDEN flag on two pages and two tabs, and returns early
  when the tab is already open. The selected tab is marked by its bar (form)
  as well as its label colour. The tab survives close and reopen and an
  editor's return, because `uiShow()` has no "from", and it resets to RADAR
  only at boot. There is no footer: the address is in NETWORK › WEB ACCESS
  and the version and source are in SYSTEM › ABOUT. A row is `SET_KEY_W` 148
  plus `SET_VAL_W` 178, inside the card's 334 (rule 26). A new row that does
  not fit belongs on a page with room, not in a scroll.
  **lvgl 8.3.11 grows every invalidated area by 5 px on each side**
  (`lv_obj_get_transformed_area`, `lv_obj_pos.c:833`), so a page switch
  flushes 762 x 390, not 752 x 380. Budget for it: `--check tabs` measures it.
- **Web console access** (`logic/web_policy.cpp`). With no Web & API password,
  every route that changes what the device runs, where it connects or who can
  log in answers 403 before any side effect, `POST /api/config` refuses the same
  fields one by one, and the panel shows a change-cached banner. The first
  password is set **only on the touchscreen**: a web route that could set it
  would let whoever reached the console first lock the owner out. A new route
  or a new `/api/config` field is classified there, with a host test, in the
  same change. `authed()` checks Host, then `Sec-Fetch-Site`, then Origin, then
  the throttle, then the password (rule 15).
- The v6 sprite/`restore()` model in the root sketch is superseded, but its
  *reason* carries forward unchanged: the panel DMA owns the PSRAM bus, so the
  renderer must repaint only what actually changed.

## Enrichment implementation

README lists the sources; these are the details that matter in the code.

- **Feeder** — readsb/tar1090 dialect, top-level `aircraft` key. Auto-retries on
  the alternate `/tar1090/data/` ↔ `/data/` path. Entries with `seen_pos > 15 s`
  are skipped so *our* coast logic owns stale positions rather than the feeder's.
  The body is streamed one aircraft at a time through one ArduinoJson element
  filter (rule 36); every string is held to its alphabet at parse
  (`logic/text_valid.cpp`) and every number must be finite and on the globe
  (`logic/geo.cpp`, `logic/feed_sanitize.cpp`). The cloud is tried only when
  the feeder is unreachable or not 200. Every body read has an overall deadline
  (`net/deadline_stream.h`), not just per-read timeouts; HTTPClient's header
  phase still has none.
- **Routes** — callsign is sanitized to `[A-Za-z0-9]` before it reaches the URL;
  it comes straight off the ADS-B wire and would otherwise be injectable. Only a
  *definitive* answer (HTTP 200 or 404) sets `routeTried` — a shed fetch must
  stay retryable, or one hiccup blanks a route for the rest of the boot. The
  route table is **loop-owned**: the task posts its cleaned result through
  `g_routeRes*` and `enrichApplyRoute()` is the only writer. A 404 is stored as
  an empty route for the rest of the boot.
- **ISS** — plain HTTP on purpose: one less ~35 KB mbedTLS handshake, and one
  less competitor for the single-slot TLS gate at a 15 s cadence. (The original
  "esp-tls leaks ~1.5 KB per connection" rationale is **retracted** — see
  `docs/V7_PORT.md` note 9.)
- **Base map** — 5×3 Esri World Dark Gray Base stitch → **provider tone
  remap** → blue-tint → coverage-lens dim → **bearing bezel** → 800×480
  RGB565. The provider (host, `{z}/{y}/{x}` template, PNG or JPEG, tone,
  no-data threshold, credit) is one block of `config.h`; swapping it is an
  edit there plus an `AR_MAP_RECIPE` bump (`logic/tile_provider.h`). The
  transient 1.9 MB mosaic and the 4 KB decoder pool are freed immediately
  after resampling. Cached to FATFS `/mp/r<km>` keyed by
  `/mp/key`, which records where the cache was built (only a new place wipes
  it), and each file ends in its own trailer carrying `AR_MAP_RECIPE` (rules 24
  and 37). Each tile is routed by what its body IS (`net/tile_slot.cpp`;
  Esri reports its format as MIXED). A JPEG passes `logic/jpeg_check.cpp` and
  is then decoded by the **vendored, patched TJpgDec** in `third_party/tjpgd/`
  (nine patches, each with a regression test that drives the bare decoder;
  `make -C tests/host fuzz-tile` fuzzes it with intra-pool redzones) straight
  into its mosaic slot, every output rectangle bounds-checked
  (`logic/tile_decode.cpp`). Do not swap it for LovyanGFX's own copy or the
  ROM one: neither can be patched. A PNG passes `logic/png_check.cpp` before
  LovyanGFX decodes it (its stride arithmetic wraps on a crafted IHDR). The
  mosaic passes the stand-in test (rule 35). The scope credits it on one
  line, "Esri · (c) OpenStreetMap" (`AR_TILE_ATTRIB_SHORT`), whenever a map is
  drawn (`logic/map_sched` `mapSchedCredit`); the layer's whole copyright
  text is in Settings › System › About (`AR_TILE_ATTRIB_FULL`) and the web
  console footer (`AR_TILE_ATTRIB_HTML`).
  Zoom is chosen as before; zoom+1 is a roadmap item. Every automatic fetch
  shares one backoff, 30 s doubling to 1 h (`logic/map_sched.cpp`); only a range
  or location change by the user bypasses it.
  **No map until the first run is done** (`MapEnv::setupDone`): on RC5's
  erased panel eight ~750 KB cache writes and a wipe, four of them a map of
  0,0, shook the screen under the location numpad and both keyboards, so
  until `[firstrun] done` the scheduler fetches, loads, re-keys and writes
  nothing, and `mapBegin()` defers its key plan and boot load to the first
  pass after it (the mount stays at boot, rule 38).
  **Flash writes are chunked at 32 KB** — one large write stalls the LCD DMA.
- **Bearing bezel** (`ui/bezel.cpp`) — a tick every 10°, longer every 30°,
  engraved into the map buffer *after* the coverage lens so it is not dimmed
  with the ground. Pixels, not objects: 36 ticks in the clip container's child
  list would cost something on every disc repaint (rule 19). The four cardinals
  are skipped because `ui_scope` draws those as LVGL bars and owns them whether
  or not a map exists — with the map off, the scope degrades to its axes and
  its compass letters rather than losing them.
- **Logos** — two tiers: RAM (24 slots) → network. **No flash tier since
  v7.3.0** (rule 22): every airline is fetched once per boot, one per 6 s
  prefetch pass, and while the TLS gate is shut a logo not already in RAM
  does not appear. The prefetch pass touches `lastUse` for every *visible*
  airline, otherwise live entries become the LRU victim and an evicted
  `LOGO_MISS` causes repeat 404s over TLS. The pack URL is pinned to a commit
  of the third-party repo. A logo is `LOGO_OK` only if its body matched
  `Content-Length`, passed `pngCheck` and decoded; a bad one backs that
  airline off (1 min to 1 h). The `/lg/` files of earlier versions stay on
  the partition as dead bytes: deleting them is a flash write too.
- **Route cache** — 192 entries in PSRAM, **RAM only since v7.3.0** (rule
  22): no flush, no boot load, no write before a reboot. After a reboot each
  route is fetched again as its aircraft appears, one per `AR_POLL_ROUTE_MS`,
  under the TLS gate. The store refuses any record `routeCleanResult()` could
  not have produced (`logic/route_table`). Upgraded partitions keep the old
  `/rt/tbl` as dead bytes: raw `RouteRec`s with no header, so **a future
  persistent tier must not reuse that path** without a key (rule 24).
- **Cache partition** — mounted once per boot by `net/fscache.cpp`, for the
  map cache, its only user since v7.3.0; formatted only when the raw
  partition is erased (rule 38).
- **TLS discipline (non-negotiable):** one secure connection at a time via
  `tlsTryAcquire()`; the aircraft feed has priority (`essential=true`); optional
  fetches are shed below the internal-heap floor. Concurrent TLS starves mbedTLS.
  Priority alone did not stop the map task holding the slot for a whole 15-tile
  stitch, so the feed's cloud pass now raises "yield wanted" while it waits
  (`logic/tls_policy.cpp`): optional callers cannot take the slot, and the map
  task hands it over between tiles and takes it back or abandons the mosaic.
  Each hand-over costs the map a new handshake, so the feed first skips
  `AR_TLS_FEED_DEFER_POLLS` (1) poll and only the next one preempts; two cloud
  polls (16 s) still sit inside the 20 s fresh window, and a `static_assert`
  keeps it that way (R2-C5). Any new long holder must yield between units of
  work the same way.

## NVS schema (Preferences namespace `"radar"`)

v5/v6 keys kept for in-place upgrade: `ssid pass lat lon lbl rng feed nstat nip
ngw nmask ndns`. v7 adds `tz` (POSIX TZ), `ppass` (panel/API password),
`mqtten mqtturi`, `nighten nightfr nightto` (quiet-hours minutes),
`wxen issen logoen mapen` (layer toggles), `units` (0 metric / 1 imperial),
`fcls` (class filter bitmask),
`faltlo falthi` (altitude filter), `watch` (watchlist prefixes) and
`fav{0..2}{lat,lon,nam}` (favourite locations).
`tempf` is v7.2.3's Fahrenheit boolean — read once by `settingsLoad()` to
migrate an existing user onto `units`, never written again.

**"No location" is `lat`/`lon` of exactly 0,0**, the shipped default
(`AR_DEFAULT_LAT/LON`, open sea in the Gulf of Guinea); a NaN or out-of-range
value is clamped to it at load. There is no "configured" key: the first run
starts from `ssid` and this test (`homeLocationSet` in `logic/validate`, which
`firstRunLocationSet` calls), so a v7.2.6 device with Wi-Fi and a real location
is configured with nothing to migrate, and one with Wi-Fi and 0,0 (a range
change wrote the default back to NVS) gets the location step at boot. A move
to 0,0 is refused everywhere: the panel's editor, `/save` and `/api/config`
(`homeMoveAllowed`); a request that leaves an unset location unset is not a
move and passes.

**Units are a DISPLAY layer and nothing else** (`core/units.h`). `g_wx.tempC`
is Celsius, `g_set.rangeKm` is kilometres, and `/api/state`, MQTT, the map
cache path `/mp/r<km>` and the track filter are all metric regardless of the
setting — verified live: with the panel reading 64 °F / SW 6, the API still
served `temp_c: 18`, `wind_kmh: 9.7`, `dist_km: 24.04`. Convert at the point
of drawing, never before. **Altitude (ft), ground speed (kt) and vertical rate
(fpm) never convert** — they are ICAO standard worldwide, arrive in those
units on the ADS-B wire, and changing them would put the panel out of step
with every other aviation source.

**Time zones** are a curated POSIX table in `core/timezones.h`, not tzdata —
newlib has no zone database and 450 KB of it in a 3 MB app partition for a
clock is not a trade worth making. The cost is that a DST-rule change needs a
firmware update. Entry names are limited to **`font_body18`'s subset**
(`0x20-0x7E`, `0xB0`, `0xB7`): the separator is a middle dot, because an em
dash is U+2014 and renders as a tofu box on the panel while looking perfectly
fine in the web UI.

## How it is actually read — measured, not assumed

**The panel sits on a desk, under a metre from the reader (~0.9 m / 3 ft).**
This is written down because it was once *assumed* to be a 1–3 m ambient wall
display, that assumption reached two full design reviews and six source
comments, and it was wrong. At 0.9 m the six faces subtend:

| face | cap height | angular size |
|---|---|---|
| `font_micro13` | 1.72 mm | 6.5′ |
| `font_body18` | 2.48 mm | 9.3′ |
| `font_val22` | 3.05 mm | 11.5′ |
| `font_id28` | 4.00 mm | 15.1′ |
| `font_clock36` | 4.96 mm | 18.6′ |
| `font_hero56` | 8.39 mm | 31.5′ |

(20/20 resolves ~5′; ISO 9241-303 puts comfortable reading at 16–22′; 11 pt
body text on a laptop at 500 mm is ~18.6′.) So **nothing on the panel is
unresolvable** — the small faces are small but legible, and the display has
headroom for *more* information rather than less. Arguments of the form "X
disappears at distance" do not apply here and should be treated as suspect.
Pixel pitch is **0.1906 mm** (177.8 mm diagonal over 933 px).

Touch is the exception: a target's size in millimetres is what it is
regardless of distance, and a fingertip is 8–10 mm.

## Conventions

- All geometry, timings and NVS keys are named in `config.h` — no magic numbers
  in modules.
- Palette and fonts are tokens in `ui/theme.h`. `altColorRGB()` is
  amber/cyan/violet/red. **No greens** — owner preference.
- Every dynamic LVGL write must be change-cached. Unchanged writes still
  invalidate and fight the panel DMA; this was the "wiggle" (rule 8).
- **`font_micro13` has a rank system, not thirteen jobs.** Two axes, no extra
  font: **letter-spacing** says what kind of thing it is (+1 tracked and
  uppercase = a label that *names* something; untracked = the thing itself),
  and **colour** says how much it matters — `C_IVORY2` heading and data,
  `C_DIM` key, `C_MUTE` meta (units, timers, registration, the PM suffix).
  Status footers are readings, so they stay untracked.
- **Never mark by hue alone when the hue is already taken.** Watchlist gold
  (#ffd77a) and altitude amber (#ffc061) are two warm yellows on 13 px text
  over a map whose own colour varies underneath them — not a channel that can
  carry a distinction. The watchlist is marked by *form* (brackets) so hue
  means altitude and nothing else.
- The **desktop harness** (`desktop/`) compiles these same `ui_*.cpp` against
  SDL2 and renders every screen and nine scenarios headless in ~2 s. Use it
  for anything about layout, typography or state; it says nothing about DMA,
  panel colour or touch. See `desktop/README.md`. `--check` drives the real
  screens through behaviour sequences (Wi-Fi rescan, coordinates, first run)
  against a model of the core's station. It runs as a configured
  device, with a placeholder Web & API password, so published images carry no
  "WEB CONSOLE OPEN" banner; `--open-console` renders the banner state.
- **The harness's ground is synthetic — never judge the MAP against it.**
  `firmware/tools/tintpreview.py` reads the provider block of `config.h`,
  fetches the real tiles and runs `maptiles.cpp`'s own RGB565 quantisation,
  tone, tint and lens arithmetic over them (`--selftest` checks the tone
  against hand values), which is the only way to see a map change short of
  the panel. Two things it settled that the harness had wrong, on CARTO: real
  `dark_nolabels` tiles averaged luma **19** (bimodal — **land 9** (57% of
  pixels), **water 38** (21%), max 41: dark land, lighter water; this file
  had the two labels swapped until v7.3.0) where the fake field averaged 76,
  and because the tint's additive floors
  (+7/+14/+26) dominate at those levels, `TINT_LUM_NUM` 16 -> 11 moved the
  disc mean only 27 -> 22. A knob that looks decisive in the harness can be
  nearly inert on the device. Esri's raw tiles run the other way (land ~68
  lighter than water 34), and the tone inverts them back to CARTO's look:
  London z8 after the tone, mean 25, land 12 (56%), water 45 (40%), roads
  and borders below land.
- Regenerate images with `firmware/tools/genassets.py`.
- **Fonts: six faces.** `font_hero56` / `font_clock36` (InterDisplay Light,
  **tnum frozen**), `font_id28` (Inter Medium), `font_val22` (Inter Medium,
  **tnum frozen** — every instrument value), `font_body18` (Inter Regular),
  `font_micro13` (JetBrains Mono Medium). Regenerate with
  `lv_font_conv --bpp 4`, and freeze tabular figures first with
  `pyftfeatfreeze -f tnum` or digits visibly jitter as they change.
  `lv_font_conv` writes its whole command line into the file's `Opts:`
  comment, so run it from the repo root with a **relative** `-o` — an
  absolute one publishes your home directory (this happened, to all six).
  **Codepoint ranges are not uniform and dropping one breaks glyphs silently:**
  hero `0x30-0x39`, clock `0x30-0x3A`,
  id28 `0x20,0x2D,0x2E,0x30-0x39,0x41-0x5A,0xB0,0xB7`,
  micro13 `0x20-0x7E,0xB0,0xB7,0x2039,0x203A` (the last two are the range
  stepper's chevrons), val22/body18 `0x20-0x7E,0xB0,0xB7`.
  The old `F_*` names survive in `theme.cpp` as aliases onto this scale.
- Generated `font_*.c` files are **OFL-1.1, not GPL** — see
  [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md).

## Testing and review (required)

The full methodology, the gates and the adoption plan are in
[`docs/TESTING.md`](docs/TESTING.md). Most gates do not exist yet: until one
does, do its check by hand and say so in the PR or merge message. The rules:

1. **Test first.** Every bug fix starts with a reproduction that fails, at the
   cheapest layer that can show it: host unit test, then harness baseline or
   assertion, then policy or image test. A bug only the panel can show gets a
   HIL item whose `/api/stalls` or `/metrics` pass value is written down
   *before* the fix (rule 27).
2. **New logic goes in the host-testable logic layer** (no Arduino, FreeRTOS
   or LVGL includes, plain C types in and out), with tests in the same change
   and at least 80% coverage per file.
3. **Gates block on `main`:**
   - lint;
   - gitleaks;
   - repo policy;
   - licences;
   - the `arduino-cli` compile with the warnings baseline;
   - size budgets;
   - the merged-image and manifest test;
   - unit tests under ASan + UBSan;
   - coverage;
   - harness baselines and repaint budgets;
   - static analysis;
   - the flasher's Playwright and axe tests;
   - fuzzing.

   Never loosen a threshold, a baseline or a budget to make CI pass without
   a reviewed reason.
4. **The builder never reviews its own work.** A separate security reviewer
   ranks the findings, the builder fixes them test-first, and the same
   reviewer re-checks until nothing CRITICAL, HIGH or MEDIUM is open. This is
   mandatory for:
   - network parsing;
   - the web console and API (`authed()`, Host and Origin checks,
     validation, escaping);
   - credentials and NVS;
   - OTA and `/update`;
   - the flasher, its binaries and the release pipeline.

   Flash writes, boot order and merged-image changes also get an HIL pass.
5. **Nothing personal is committed or published.** No credentials, home
   coordinates, private IPs, network names or host paths. Fixtures are
   synthetic, and real feeder captures never are, because aircraft positions
   reveal the receiver. **Published images are harness renders at the demo
   location** (`desktop/demo_home.h`), never panel captures: a capture shows
   the map around home, and its clock plus per-aircraft distances let anyone
   with public ADS-B history trilaterate the receiver. "Rounded" coordinates
   are not a redaction — two decimals is half a kilometre. Run a leak hunt
   before publishing anything.
6. **`main` is production.** Pages serves the installer (`flasher/`), the
   licence texts and a small root page from `main`, not the whole repo: a
   root `_config.yml` excludes the rest, and the policy rule `pages-scope`
   fails when a new top-level path is neither excluded nor allowed.
   `flasher/*.bin` change only in a release commit made from CI-built,
   checksummed artefacts. No merge, tag, release, OTA or flash without the
   owner's OK.
7. **Integration:**
   1. CI is green on the branch tip (full SHA).
   2. Merge with `--no-ff`, the message in a file.
   3. Verify `main`'s CI by the full merge SHA.
   4. Tag `vX.Y.Z` = `AR_VERSION`.
   5. Record a HIL checklist in `docs/hil/`.
   6. Soak the RC on the panel before the installer moves.
8. **Never install the merged image on a configured device** (rule 28). First
   install is tested on a spare or erased board.

**What runs today (v7.3.0), all locally; there is no CI yet.** `make -C
tests/host` builds and runs the `logic/` unit tests under ASan and UBSan (it
links OpenSSL 3's libcrypto as the oracle for the OTA framing), and `make -C
tests/host coverage` prints per-file line coverage against the 80% gate.
`tools/policy-check.sh` is the repo-policy gate: run it before every commit,
with `$AR_PRIVATE_IDENTIFIERS` naming the out-of-repo identifier list (it
reports entry numbers, never values, and refuses a list inside the repo); it
prints `FAIL [check] file:line` and never the matched text. `tests/web/`
holds the Playwright tests (`run.sh` for the console's CSP and XSS tests,
`npm test` for the flasher), and `tests/release/*.sh` check a built ELF (no
`AR_DIAG` endpoints, the rollback hook present). Published images come only
from `tools/release-build.sh`, which compiles without host paths, signs the app
through `tools/ota-sign.sh <in.bin> <out.bin>` with the key named by
`$AR_OTA_KEY`, merges with `--flash-mode keep` and writes the SHA-256 files;
`tests/tools/test_ota_sign.sh` checks the signer with throwaway keys. The
private key never enters the repo, a log or a message.

## Network environment (troubleshooting)

The feeder typically runs on a separate host; adapt to your own setup.

- Give the ESP32 a stable address — a DHCP reservation, or the on-device
  static-IP screen.
- On an adsb.im Raspberry Pi, port 80 is the Flask config app (a 404 there is
  *expected*) and tar1090 is on **port 8080** at `/data/aircraft.json`.
- If the feeder is on a different VLAN/subnet than the display, the firewall
  needs a pass rule for **TCP → &lt;feeder-ip&gt;:8080**. If the panel shows CLOUD
  instead of your local source, suspect that rule or a wrong feeder URL first —
  `POST /api/probe` (`curl -u admin --data-urlencode url=<feeder-url>
  http://airradar.local/api/probe`) runs the fetch from the device and settles
  it. It needs a Web & API password to be set.
