// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// config.h — AirRadar v7 global configuration
// All tunables, defaults, layout geometry and NVS keys live here.
// Rule: no magic numbers in module code — put them here and name them.
#pragma once
#include <stdint.h>

// ============================================================
//  Identity
// ============================================================
#define AR_VERSION       "7.3.0"
// Contact URL included on purpose: several keyless APIs (Planespotters for
// one) reject a bare product token with 403. The version is AR_VERSION, never
// a literal: rc1 told every upstream it was 7.2 (R2-C6).
#define AR_USER_AGENT    "ESP32-AirRadar/" AR_VERSION " (+https://" AR_REPO_URL ")"
#define AR_REPO_PATH     "MrRonco/AirRadar"
#define AR_REPO_URL      "github.com/" AR_REPO_PATH
#define AR_AUTHOR        "Franco Raso"
#define AR_AUTHOR_LINE   "A hobby ADS-B radar by " AR_AUTHOR
#define AR_MDNS_NAME     "airradar"

// ============================================================
//  Defaults (all owner-specific values are set at runtime; repo ships neutral)
// ============================================================
#define AR_DEFAULT_LAT   0.0
#define AR_DEFAULT_LON   0.0
#define AR_DEFAULT_TZ    "UTC0"           // POSIX TZ, e.g. "EST5EDT,M3.2.0,M11.1.0"
#define AR_DEFAULT_FEED  "http://adsb.local:8080/data/aircraft.json"
#define AR_LOCAL_SRC_NAME_MAX 12          // display name derived from feeder host

// ============================================================
//  Timing (ms unless noted)
// ============================================================
#define AR_POLL_LOCAL_MS     2000         // own feeder: no rate limit
// Cloud fallback (adsb.lol). Do not shorten it. adsb.lol's API page says "no
// key: 500 requests/day per IP" (checked 2026-11-28): at 8 s that is 500
// requests in about 67 minutes, which matches when its HTTP 429s began on
// the panel. The quota is the likely cause, not a measured one. A cadence
// that fits the quota is a v7.4 item (docs/ROADMAP.md).
#define AR_POLL_CLOUD_MS     8000
#define AR_POLL_STATS_MS    15000         // feeder stats.json (msg rate)
#define AR_POLL_WEATHER_MS  (15UL*60UL*1000UL)   // Open-Meteo
// After a weather poll that lost the TLS race or never started (logic/wx_retry).
#define AR_WX_RETRY_MS      30000UL
// After a weather poll that failed, doubling to AR_POLL_WEATHER_MS.
#define AR_WX_FAIL_MS       60000UL
#define AR_POLL_ISS_MS      15000         // open-notify
// Background route walk: one adsbdb lookup per interval for a visible aircraft
// that hasn't been tried yet. Routes used to resolve for the SELECTED aircraft
// only, so at most one flight on screen could ever show origin/dest. Keep this
// interval polite — adsbdb is a free keyless API run by one person.
#define AR_POLL_ROUTE_MS     9000
#define AR_STALE_TRACK_MS   20000         // fresh -> coasting
#define AR_DROP_TRACK_MS    60000         // coasting -> dropped
#define AR_STALE_FEED_MS    30000         // "STALE" banner threshold
#define AR_UI_TICK_MS         250         // card refresh cadence
#define AR_BLIP_GLIDE_MS      900         // target position ease duration
#define AR_MQTT_PUB_MS       5000         // state publish cadence
#define AR_SEENPOS_SKIP_S    15.0f        // local feed: skip stale positions

// ============================================================
//  Capacities
// ============================================================
#define AR_MAX_TRACKS        40
#define AR_MAX_SCAN_APS       7
#define AR_MAX_FAVS           3
#define AR_WATCHLIST_LEN     48           // comma-separated prefixes
#define AR_NET_TASK_STACK  12288          // TLS needs headroom
// Network tasks (rule 45, net/net_tasks.cpp). The heap-dip diagnostic
// (v7.3.0 RC8) found 36% of the deepest internal drop was three of these
// stacks, 12,800 B each plus a 368 B TCB. The stack stays in INTERNAL RAM:
// RC9 moved it to PSRAM, saving 12.8 K a task, and the whole screen wiggled
// on the cloud feed (HIL 33(b), blind A/B), so that was reverted. The
// stacks as the cause are inferred by elimination; RC10's own HIL 33(b)
// confirms it or points at the RC9 changes kept below. What is
// kept is the cap: at most the feeder plus AR_NET_OPTIONAL_MAX others are
// alive at once (logic/net_cap), so the third task never stacks up.
#define AR_NET_TASK_PRIO        1         // every network task, as before
#define AR_NET_TASK_CORE        0         // threading contract: tasks on core 0
#define AR_NET_OPTIONAL_MAX     1         // route, wx, iss, logo, mapfetch: one at a time
// A deferred kind keeps its place in the queue (oldest first, logic/net_cap)
// while it keeps asking; one that has not asked for this long has given up.
// It must outlast the longest retry below plus a long loop pass (a 300 ms
// flash write, rule 22).
#define AR_NET_WANT_TTL_MS   3000
// How soon a deferred route lookup or map fetch asks again. wx, iss and logo
// simply stay due and ask on the next loop pass.
#define AR_NET_DEFER_RETRY_MS 500
// A task that has not parked this long after its spawn is reported once on
// the console and on /metrics (airradar_net_task_stuck_total, and the gauge
// airradar_net_tasks_stuck while it lasts) and is never deleted: only a
// parked task can be proven not to be running. Longer than any bounded
// fetch of the other kinds: route and wx are TCP 5 s + TLS 10 s + headers
// 10 s + body 10 s, a logo the same with a 15 s body, the ISS 3 + 10 + 6 s,
// the feeder 62 s (AR_CLOUD_HEAD_MS), each plus DNS.
#define AR_NET_TASK_STUCK_MS (5UL * 60UL * 1000UL)
// The map has its own (code review round 1, M2): a slow but healthy mosaic
// may run to AR_MAP_MOSAIC_MS and then finish the tile it is on.
#define AR_NET_MAP_STUCK_MS  (AR_MAP_MOSAIC_MS + AR_MAP_TILE_WORST_MS + 60000UL)
// What a reported stuck task does to the slot (security M3): it stops
// counting against AR_NET_OPTIONAL_MAX, so one more optional kind may run
// beside it, and a stuck task blocks only its own kind, as before the cap.
// At most this many are relieved at once, so the worst case is the feeder,
// one live optional task and one stuck one: one extra 12,800 B internal
// stack and one 368 B TCB beyond the cap, plus whatever the stuck task's own
// connection holds (which it held anyway).
#define AR_NET_STUCK_RELIEF_MAX 1

// ============================================================
//  Screen geometry (800x480) — matches the browser-verified mock 1:1
// ============================================================
#define SCR_W 800
#define SCR_H 480
// Scope (radar circle)
#define SCOPE_CX 400
#define SCOPE_CY 240   // true centre
#define SCOPE_R  212   // disc 120,687 -> 141,196 px (+17%)
#define MAP_SIZE (SCOPE_R*2)              // disc diameter — the map's SCALE reference
// The base map is full-bleed: it fills the panel and is dimmed outside the
// coverage circle, so the disc reads as a lens over live receiver coverage.
// Dimming is not decoration — it is what lets the cards stay LV_OPA_COVER over
// the map instead of needing translucency (and losing LV_COVER_RES_COVER).
#define MAP_W 800
#define MAP_H 480
#define MAP_DIM_PCT   30                  // brightness outside the circle, %
#define MAP_DIM_FEATHER 10                // px of soft falloff at the edge
// Cards
#define CARD_W   168   // tangent to the disc, 8 px gutter
#define CARD_TALL_H 376
#define CARD_SHORT_H 52
#define CARD_L_X  12
#define CARD_R_X  (SCR_W - 12 - CARD_W)   // 620
// 24/412, not 28/416. The stack ran 28..468 -- optical centre 248 against the
// disc's 240, with a 28 px top margin and a 12 px bottom one. The 28 was
// reserved for the corner controls, but that is a RIGHT-EDGE reservation, not a
// full-width one. Now centre 244, margins 24/16.
#define CARD_TOP_Y 24
#define CARD_BOT_Y 412
#define CARD_RADIUS 17
// Bottom band: range stepper | clock | gear. The weather pill is gone — it now
// heads the Overview card, which vacates the vertical axis so the compass N can
// never be occluded again.
#define RNG_PILL_Y  CARD_BOT_Y
#define CLOCK_X     620   // aligns under the Selected card
// Bare glyph in the very top-right corner, clear of the Selected card at
// y=28. Drawn small so it does not crowd the card, but its touch area is
// expanded to 48 px via lv_obj_set_ext_click_area.
// Both marks are centred in a notional GEAR_S cell, and both float inside it:
// "?" sets 12 px of the 26 and the cog 16. So the 10 px gap between the CELLS
// rendered as a 24 px gap between the MARKS, and the "?" read as marooned
// rather than paired with the cog. HELP_CELL_X is therefore derived from the
// gap we actually want to see — 12 px of clear air between the two glyphs.
#define GEAR_S      26
#define GEAR_X      (SCR_W - 12 - GEAR_S)   // 762; the cog's ink lands 768..781
#define GEAR_Y      2
#define HELP_X      (GEAR_X - 24)           // 738; the "?" ink lands 745..755
#define HELP_Y      GEAR_Y
// Overlay screens (settings, legend) share one margin. Main keeps CARD_L_X 12
// because that is a TANGENCY constraint -- the cards touch the disc -- not a
// margin, and changing it would break the composition's best decision.
#define PAGE_PAD    20
// Touch is a SEPARATE pair of plates, deliberately not centred on the glyphs:
// centring a 12 px mark in a 48 px target is what forced them apart to begin
// with. The plates TILE the corner and meet at CORNER_SPLIT, the middle of the
// visual gap, so every tap up here resolves to exactly one control. The old
// symmetric ext_click_area overlapped its neighbour by 11 px — and reached
// 10 px down into the Selected card, which starts at CARD_TOP_Y.
#define CORNER_SPLIT   761
#define CORNER_LEFT    702
// Deliberately tied to CARD_TOP_Y: the plates must stop where the Selected card
// begins or taps on its corner open Settings. Centring the card stack (24/412)
// therefore costs these plates 4 px of height, 28 -> 24. Accepted: they are
// 59 and 39 px WIDE, they sit against the physical top edge so you cannot
// overshoot upward, and the glyph ink (y 7..22) stays comfortably inside.
// C6. Was CARD_TOP_Y (24 px = 4.6 mm at 0.1906 mm/px), under the 6.35 mm
// floor, defended in a comment as "they sit against the physical top edge so
// you cannot overshoot upward". That is a Fitts's-Law-with-a-MOUSE argument --
// a screen edge is an infinite target for a cursor. It does not transfer to
// touch: a finger aiming 3 mm high lands on the bezel and registers nothing.
//
// The reason given for stopping at the card was that taps would open Settings.
// Checked: buildSelected() never sets LV_OBJ_FLAG_CLICKABLE on the card or its
// container, and s_clip spans x 188-612, nowhere near x 702-800. The card's
// top-right corner has no action to steal, so the invisible plate can grow
// over it for free. Only the plate grows; the glyphs stay at GEAR_Y.
#define CORNER_TOUCH_H 44

// ============================================================
//  Altitude ramp — ONE definition
// ============================================================
// These were duplicated: theme.h held C_ALT_* for the legend and the cards,
// while core/state.cpp's altColorRGB() -- the path that actually colours every
// glyph on the scope -- carried its own hardcoded bytes. Both comments claimed
// "cyan left the ramp"; only one of them was changed when it did, so the tokens
// and the glyphs disagreed. config.h is the one header both layers already
// include, so the ramp lives here and theme.h/state.cpp derive from it.
//
// Luminance descends 0.599 -> 0.49 -> 0.321 so low/near reads loud without
// consulting the legend. No cyan: that means "live" and nothing else.
#define AR_ALT_LOW_RGB   0xffc061   // below 10,000 ft  — amber
#define AR_ALT_MID_RGB   0xa8bfc9   // 10k–30k          — ice/steel
#define AR_ALT_HIGH_RGB  0x9b8ce0   // above 30,000 ft  — violet
#define AR_ALT_NONE_RGB  0xaab4c0   // altitude unknown — ivory2

// ============================================================
//  Range steps (km)
// ============================================================
#define AR_RANGE_STEPS {50, 100, 150, 250}
#define AR_RANGE_DEFAULT 100
#define AR_CLOUD_RADIUS_NM_CAP 250

// ============================================================
//  Data sources (all keyless)
// ============================================================
// adsb.lol: readsb's /v2/point dialect, ODbL 1.0. airplanes.live, the
// provider until v7.3.0, now answers every keyless request with 403.
#define AR_CLOUD_API   "https://api.adsb.lol/v2/point/"              // lat/lon/radiusNM
// ODbL 1.0 asks for a notice wherever adsb.lol's data is shown. Shown ONLY
// while the cloud is the source (logic/feed_credit decides; owner decision).
// The panel copy is one font_micro13 line in the band above the Overview
// card: at most CARD_W / 8 px = 21 characters, 7-bit ASCII. The web footer
// carries the full sentence README and THIRD-PARTY-NOTICES use, linked.
// A provider swap changes all three (tests/host/test_feed_credit).
#define AR_CLOUD_CREDIT "ADS-B: adsb.lol, ODbL"
#define AR_CLOUD_CREDIT_HTML \
  "Aircraft: Contains information from <a href='https://www.adsb.lol'>adsb.lol</a>, " \
  "which is made available under the " \
  "<a href='https://opendatacommons.org/licenses/odbl/1-0/'>Open Database License (ODbL) 1.0</a>"
#define AR_ROUTE_API   "https://api.adsbdb.com/v0/callsign/"         // + CALLSIGN
#define AR_WX_API      "https://api.open-meteo.com/v1/forecast"      // ?lat&lon&current=...
// Plain HTTP on purpose: open-notify needs no TLS at all, and one less secure
// fetch is one less ~35 KB mbedTLS handshake against a tight internal heap.
// NOTE: the older "esp-tls leaks ~1.5 KB per connection" rationale recorded
// here did NOT survive re-measurement on 2026-07-29 — a 90 s window in which
// the TLS connection counter never moved still lost 6.8 KB of internal heap.
// Treat that figure as unproven; the live drain tracks feeder poll count.
#define AR_ISS_API     "http://api.open-notify.org/iss-now.json"
#define AR_TLS_HEAP_FLOOR (45 * 1024)   // below this, optional TLS is shed
// Free SIZE alone is the wrong test: mbedTLS wants a ~16.4 KB CONTIGUOUS
// record buffer, so a fragmented 60 KB heap still fails the handshake while
// reporting plenty free. Field-measured: heap_largest sat at 11 KB while
// heap_free was 30 KB. Both tests must pass before an optional TLS fetch runs.
#define AR_TLS_BLOCK_FLOOR (20 * 1024)
// What one network task's creation takes from internal RAM before the task
// can ask for anything (rule 45, RC10 review L-2): the AR_NET_TASK_STACK
// stack and the 352 B TCB, each plus the allocator's 12 B and rounded (to
// 512 and 16): 12,800 + 368 = 13,168 B. A loop-side check made before a
// spawn adds it to the floors, so the task's own check, made with its stack
// already taken, sees what loop saw (rule 11).
#define AR_NET_TASK_TCB_B       368
#define AR_NET_TASK_INTERNAL_B  (((AR_NET_TASK_STACK + 12 + 511) / 512) * 512 + AR_NET_TASK_TCB_B)
// A loop-side heap refusal is counted once per episode, not per ask (RC10
// review round 2, R2-L2): the map's prefetch asks the gate every pass. An
// episode ends at an open verdict this long after its last shut one, and a
// shut verdict this long after the last one counts again (round 3, I-R3-3),
// so the count is at most one per hold whatever the asking rate, and a
// shortage that lasts keeps counting instead of reading as a single 1.
#define AR_NET_HEAP_SHUT_HOLD_MS 5000
// ---- Base-map provider: everything that names one is in this block ----
// Swapping provider is an edit here and an AR_MAP_RECIPE bump (rule 24);
// logic/tile_provider documents the pieces. The swap checklist:
//   1. this block: host, path, format, the credits (short, full, HTML,
//      licence), tone, no-data luma;
//   2. AR_MAP_RECIPE + 1: every older file then fails its trailer, is never
//      drawn, and is overwritten in place by the next fetch (no wipe, no
//      boot write -- logic/cache_rec);
//   3. re-measure AR_TILE_NODATA_LUMA on the new provider's stand-in tile;
//   4. preview the tone with firmware/tools/tintpreview.py (reads this block);
//   5. the pinned tests in tests/host/test_tile_provider.cpp:
//      tile_provider_is_esri_world_dark_gray_jpeg,
//      tile_tone_configured_is_esris_remap,
//      tile_attribution_is_esris_copyright_text -- everything else there
//      reads this block and should pass unchanged;
//   6. desktop/fakemap.cpp's ground levels (tintpreview --stats);
//   7. the credit in README.md (three places) and THIRD-PARTY-NOTICES.md.
// v7.3.0: Esri World Dark Gray Base, keyless (B12: the previous keyless
// endpoint began serving one "API KEY REQUIRED" tile for every z/x/y). A
// base with no labels: the scope wants a GROUND, not a map -- the disc
// already carries glyphs, callsigns and numerals. Esri has announced this
// layer's retirement for December 2029 (docs/ROADMAP.md: a key-based
// provider).
#define AR_TILE_HOST   "server.arcgisonline.com"
// {z} {x} {y}; Esri's REST order is z/y/x.
#define AR_TILE_PATH   "/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile/{z}/{y}/{x}"
#define AR_TILE_FMT_PNG   0   // validated by logic/png_check, drawn by LovyanGFX
#define AR_TILE_FMT_JPEG  1   // validated by logic/jpeg_check, decoded by logic/tile_decode
#define AR_TILE_FORMAT AR_TILE_FMT_JPEG
// The credit, in three forms (tests/host/test_tile_provider holds each):
// SHORT is the panel's, under the scope: one line of font_micro13 (24
// columns, 192 px, centred between the cards). "(c)" because micro13 has no
// copyright sign; the separator is U+00B7, which it has. Why this is enough:
//   - Esri (developers.arcgis.com/documentation/esri-and-data-attribution/
//     static-maps/): "Esri" on or near the map, unobstructed -- at minimum
//     the word "Esri" where space is limited; the data sources may be in an
//     accessible UI or another accessible place such as a credits page.
//   - OSMF Attribution Guidelines: "(c) OpenStreetMap" is an acceptable
//     form, in a corner of the map, readable without interaction; the ODbL
//     must be findable.
//   Neither sets a size: legibility is what counts (0.9 m, see CLAUDE.md).
// FULL is the layer's own copyrightText (its ?f=json metadata), whole, in
// 7-bit ASCII, for Settings > System > About, where it wraps to two lines
// with AR_TILE_DATA_LICENCE beneath. HTML is the same words for the web
// console footer and README; FULL with "(c)" as "&copy;" must equal it.
#define AR_TILE_ATTRIB_SHORT "Esri \xC2\xB7 (c) OpenStreetMap"
#define AR_TILE_ATTRIB_FULL \
  "Esri, HERE, Garmin, (c) OpenStreetMap contributors, and the GIS user community"
#define AR_TILE_ATTRIB_HTML \
  "Esri, HERE, Garmin, &copy; OpenStreetMap contributors, and the GIS user community"
#define AR_TILE_DATA_LICENCE "OpenStreetMap data: ODbL"
// Provider tone remap (logic/tile_provider), applied to each pixel's luma
// before the tint: L' = clamp(BASE + (PIVOT - L) * NUM / DEN), C integer
// arithmetic. The identity is 0, 0, -1, 1. For Esri World Dark Gray Base it
// inverts the ground about its land grey: land (~68) falls to ~12, open
// water (34) rises to 43, and the lighter roads and borders (81 and up) go
// to 0. Esri's raw polarity (light land, dark water) is the opposite of
// CARTO dark_nolabels' (land 9, water 38), so the inversion KEEPS the
// scope's look: dark land, lighter water. Previewed with
// firmware/tools/tintpreview.py, which reads these four from this file.
#define AR_TILE_TONE_BASE   12
#define AR_TILE_TONE_PIVOT  68
#define AR_TILE_TONE_NUM    26
#define AR_TILE_TONE_DEN    28
// A tile whose mean luma (logic/tile_provider swap565Luma) is at least this is
// the provider's "no data" stand-in, and the mosaic is refused, not cached
// (logic/tile_guard). Esri's is light grey with white text, mean 204.7; its
// real dark-grey tiles average 65-76. Above 255 turns the rule off.
#define AR_TILE_NODATA_LUMA 160
// The map cache's recipe (rule 24): everything the cached pixels depend on
// besides the place -- provider, style, tone, tint, lens, bezel, resample.
// Bump it whenever any of them changes; an older file then fails its own
// trailer, is never drawn (logic/cache_rec MAPC_REJECT), and is refetched
// and overwritten in place, with no wipe and no write at boot.
// 1 = dark_all @1.6  2 = nolabels @1.1  3 = +bezel  4 = + per-file trailer
// 5 = Esri World Dark Gray Base, tone remap (v7.3.0)
#define AR_MAP_RECIPE 5

// ============================================================
//  NVS (Preferences) — namespace + keys.  v5/v6 keys kept for upgrades.
// ============================================================
#define AR_NVS_NS "radar"
// existing since v5/v6:
//   ssid,pass (wifi) · lat,lon (home) · lbl (labels) · rng (range km)
//   feed (feeder url) · nstat,nip,ngw,nmask,ndns (static ip)
// new in v7:
#define K_TZ        "tz"        // POSIX TZ string
#define K_PPASS     "ppass"     // panel/API password ("" = open)
#define K_MQTT_URI  "mqtturi"   // mqtt://user:pass@host:port
#define K_MQTT_EN   "mqtten"    // bool
#define K_NIGHT_EN  "nighten"   // bool
#define K_NIGHT_FROM "nightfr"  // minutes since midnight (e.g. 1380 = 23:00)
#define K_NIGHT_TO  "nightto"   // minutes since midnight (e.g. 360 = 06:00)
#define K_WX_EN     "wxen"      // weather strip on/off
// Night mode: how long a tap keeps the backlight up, and how long a newly
// seen emergency squawk does. Both are one-shots, not toggles -- the panel
// returns to dark on its own.
// Unit conversions used in more than one translation unit. ONE definition:
// the altitude ramp was duplicated across two files with the same wrong
// comment on both copies, and that is how it stayed wrong (C2).
// A knot is one nautical mile per hour, so both readings share the number.
#define AR_KM_PER_NM   1.852f     // also knots -> km/h
#define AR_DEG2RAD     0.01745329f

// How long after the last range tap before the NVS write and the map refetch
// happen. Long enough to absorb a burst of taps, short enough not to be lost
// to a reboot in between.
// Above this the panel and the web console both show a flight level. ONE
// definition -- the console had its own 18000 and disagreed with the panel in
// the same table the panel's numbers appear in.
#define AR_FL_TRANSITION_FT 10000
#define AR_STR2(x) #x
#define AR_STR(x)  AR_STR2(x)

#define AR_RANGE_COMMIT_MS 700

#define AR_NIGHT_WAKE_MS   (30 * 1000)
#define AR_NIGHT_ALERT_MS  (60 * 1000)

#define K_UNITS     "units"     // 0 = metric, 1 = imperial. DISPLAY ONLY --
                                //  g_wx.tempC, g_set.rangeKm, /api/state and
                                //  MQTT all stay metric. See core/units.h.
#define K_TEMP_F    "tempf"     // v7.2.3 and earlier. Read once to migrate a
                                //  Fahrenheit user onto K_UNITS, then ignored.
#define K_CLOCK24   "clk24"     // true = 24-hour clock, false = 12-hour + AM/PM
#define K_ISS_EN    "issen"     // ISS layer on/off
#define K_LOGO_EN   "logoen"    // operator monogram/logo tile on/off
#define K_MAP_EN    "mapen"     // map base layer on/off
#define K_FILT_CLS  "fcls"      // bitmask: 1=airliner 2=light 4=heli 8=mil 16=other
#define K_FILT_ALT_LO "faltlo"  // ft, 0 = off
#define K_FILT_ALT_HI "falthi"  // ft, 0 = off
#define K_WATCH     "watch"     // comma-separated reg/callsign prefixes
#define K_FAV_BASE  "fav"       // fav0lat fav0lon fav0name ... fav2*
#define AR_FILT_CLS_ALL 0x1F

// ============================================================
//  Behaviour switches
// ============================================================
#define AR_USE_INTER_FONTS 1    // 0 = fall back to built-in Montserrat everywhere

// --- security review 2026-11 (wp-web) ---
// Input caps. An SSID is at most 32 octets and a WPA2 passphrase at most 63
// (802.11); anything longer was stored, the reboot could not join, and the
// panel needed the touchscreen to recover (review C13/S10).
#define AR_SSID_MAX          32
#define AR_WIFI_PASS_MAX     63
// Web & API password: long enough not to be guessed in the throttle window,
// short enough for Basic auth's HTTP_MAX_BASIC_AUTH_LEN (256 base64 chars).
#define AR_PPASS_MIN          8
#define AR_PPASS_MAX         64
// Feeder URL and MQTT URI. The feeder job snapshots into a 160-byte buffer
// (net/feeder.cpp FEED_URL_MAX), so a longer URL was silently truncated.
#define AR_URL_MAX          159
// Panel banner shown while no Web & API password is set: above the disc
// (whose top is SCOPE_CY - SCOPE_R = 28) and between the card columns.
#define PW_BANNER_Y           4
#define PW_BANNER_H          20
#define PW_BANNER_PAD        10
// adsb.lol's ODbL credit (AR_CLOUD_CREDIT), only while the cloud is the
// source: one font_micro13 line in the band above the Overview card, in
// that card's column (x 12-179, rows 7-19). Row 7 is the banner text's row,
// PW_BANNER_Y + (PW_BANNER_H - 13) / 2, so the two read as one band. Clear
// of the card (top 24), the disc's column (x 188) and the banner (x 209).
// desktop's `--check cloudcredit` holds every one of those numbers.
#define FEED_CREDIT_X  CARD_L_X
#define FEED_CREDIT_Y  (PW_BANNER_Y + 3)
// Diagnostic endpoints that dump raw memory (/api/heapwalk). OFF in every
// release: the dump can contain freshly saved secrets (review S6). Define it
// here, or as -DAR_DIAG in a local build_opt.h, only on a bench unit.
// #define AR_DIAG 1
// Request gate in front of WebServer (svc/web_gate.cpp, review S4). A request
// is parsed only once it has fully arrived; these bound what "fully" may be.
// The head must fit one TCP segment (lwIP peeks one), and head + body must fit
// the 5760-byte receive window, or FIONREAD could never show it complete.
#define AR_WEB_LINE_MAX         1024    // request line
#define AR_WEB_HEAD_MAX         1436    // = CONFIG_LWIP_TCP_MSS
#define AR_WEB_HEADERS_MAX        32
#define AR_WEB_BODY_MAX         4096    // form and API bodies (brief: <= 8 KB)
#define AR_WEB_UPLOAD_MAX  (3145728 + 8192)   // app slot + multipart framing
#define AR_WEB_REQ_DEADLINE_MS  2000    // accept -> complete request
// OTA rollback (svc/ota.cpp, review S7a): a new image is marked valid after
// one loop pass with Wi-Fi up this long, or after the timeout without Wi-Fi.
// A reset before that boots the previous image.
#define AR_OTA_CONFIRM_SETTLE_MS   (15UL * 1000UL)
#define AR_OTA_CONFIRM_TIMEOUT_MS  (120UL * 1000UL)
// A failed mark-valid is retried this often until it succeeds (review R2-S9).
// Each attempt is an otadata flash write, which shakes the panel (rule 22).
#define AR_OTA_CONFIRM_RETRY_MS    (10UL * 1000UL)
// Failed-login back-off (logic/auth_throttle.cpp, review S12), per client
// address: free failures, then a lockout doubling per failure up to the cap.
// Only attempts that carry credentials count. The touchscreen is never locked.
#define AR_AUTH_FREE_FAILS          5
#define AR_AUTH_LOCK_MS        (30UL * 1000UL)
#define AR_AUTH_LOCK_MAX_MS    (15UL * 60UL * 1000UL)
#define AR_AUTH_FORGET_MS      (15UL * 60UL * 1000UL)
// Unauthenticated settings writes (logic/write_limit.cpp, review R2-S3): any
// two at least this far apart, and two home moves (map + weather refetch, a
// 750 KB flash write) at least a minute apart. Never applied once a password
// exists, since every request is then authenticated.
#define AR_WEB_WRITE_GAP_MS     (3UL * 1000UL)
#define AR_WEB_HOME_MOVE_GAP_MS (60UL * 1000UL)
// Response writes (svc/web_gate.cpp, logic/send_budget.cpp, review R2-S2): one
// response may hold loop() this long, from its first byte, however slowly the
// client reads; then it is cut off and the socket closed. The largest ordinary
// response, the console page, needs a few ms on a LAN. /screen.bmp (1.15 MB,
// password only) gets its own, longer budget. The slice is the longest single
// wait for send-buffer space, and so the overrun past either budget.
#define AR_WEB_SEND_BUDGET_MS   1500
#define AR_WEB_BMP_BUDGET_MS    (10UL * 1000UL)
#define AR_WEB_SEND_SLICE_MS      20
// /update body (svc/web_gate.cpp, logic/multipart, review R3-S7). The stock
// multipart parser could hold loop() for ever on a malformed body; ours stops
// after IDLE without a byte or TOTAL overall, whichever comes first. TOTAL
// still allows a full 3 MB slot at ~26 KB/s; a LAN upload of today's 1.7 MB
// image takes well under 20 s. CHUNK is the PSRAM read buffer.
#define AR_WEB_UPLOAD_IDLE_MS   5000    // = the core's HTTP_MAX_POST_WAIT
#define AR_WEB_UPLOAD_TOTAL_MS  (120UL * 1000UL)
#define AR_WEB_UPLOAD_SLICE_MS    50
#define AR_WEB_UPLOAD_CHUNK     4096

// --- security review 2026-11 (WP-B) ---
// Largest airline logo PNG we will hand to the decoder. The pack ships 90x90;
// the bound only has to be generous, because what it really excludes is the
// 32-bit stride wrap in lgfx_pngle (S2) -- see logic/png_check.h. Tiles are
// bounded by their own 256 px edge in maptiles.cpp.
#define AR_LOGO_PNG_MAX_PX   512
// Base map scheduler (logic/map_sched). Every AUTOMATIC fetch -- the cache
// prefetch, the self-heal and the retry -- waits behind one shared backoff
// that starts at the old 30 s retry delay and doubles to a cap. A range press
// or a location edit is not automatic and fetches at once (security review C1:
// the prefetch respawned a TLS task on every loop pass while the CDN failed).
#define AR_MAP_RETRY_MS        30000
#define AR_MAP_HEAL_MS         15000
#define AR_MAP_BACKOFF_CAP_MS  (60UL * 60UL * 1000UL)
// Feeder numbers are bounded once, at the wire (logic/feed_sanitize), so the
// UI's float->int casts can never see NaN or a value out of int range (C3).
#define AR_FEED_GS_MAX_KT      2000
#define AR_FEED_VRATE_MAX_FPM  32000
#define AR_FEED_ALT_MIN_FT     (-1500)
#define AR_FEED_ALT_MAX_FT     100000
// Airline logos (net/logos.cpp, logic/logo_policy). The pack is pinned to a
// commit so what the device decodes is a fixed, reviewable set of files, not
// whatever the repository's main branch says today (S9).
#define AR_LOGO_PACK_SHA       "378a5a9682c081be84647896a0095f9960036011"
// Logos are RAM only since v7.3.0 (rule 22: every FATFS write shakes the
// whole screen). Upgraded partitions still hold /lg/<ICAO> files as dead
// bytes: v7.2.6's header-less ones, and the v7.3.0 release candidates' with
// an 'L' 'G' recipe-2 header. A future persistent tier must use a new path,
// or a header that rejects both (rule 24).
// A body that is not a usable logo backs that airline off from 1 min to 1 h,
// so a broken or hostile file is not re-downloaded every 5 s forever.
#define AR_LOGO_BAD_BACKOFF_MS      60000
#define AR_LOGO_BAD_BACKOFF_CAP_MS  (60UL * 60UL * 1000UL)
// The map cache is the only FATFS writer left (rule 22; tools/policy-check.sh
// fatfs-owner). Its chunked write opens only once no flash operation has
// happened for this long (logic/flash_gate), which keeps the open clear of
// the map's own wipe, re-key or corrupt-file remove.
#define AR_FS_WRITE_GUARD_MS    5000
// Overall body deadlines (logic/fetch_budget, C8). The per-read timeouts stay
// as they were; these bound the whole transfer, so a drip-feeding upstream
// can hold a task, its in-progress flag and the TLS slot for this long and no
// longer. Byte caps bound bodies whose content is skipped by a filter.
#define AR_FEED_LOCAL_BODY_MS   8000
#define AR_FEED_CLOUD_BODY_MS   15000
#define AR_FEED_BODY_MAX_BYTES  (4UL * 1024UL * 1024UL)
// Chunked transfer coding (logic/http_body; the cloud fallback speaks
// HTTP/1.1, rule 41). A chunk-size line, extensions included, and the
// trailer section are framing that is read and thrown away: these bound how
// much of it a server can make us read. A real size line is a few hex digits
// (an 8-digit size is 4 GB); trailers are rare and short.
#define AR_HTTP_CHUNK_LINE_MAX  256
#define AR_HTTP_TRAILER_MAX     1024
// A failed cloud attempt backs the cloud off (logic/cloud_gate): from
// AR_POLL_CLOUD_MS, doubling, to this cap. Each attempt is a full TLS
// handshake (~35 KB of internal heap and the single TLS slot, rule 11), and
// v7.3.0 made one on every poll for as long as the cloud failed -- every
// AR_POLL_LOCAL_MS, 1,800 an hour, when it had never reached the cloud. At
// the cap it is 12 an hour, and at most 7 in the first 10 min. The cost is
// that a cloud which recovers is used up to 5 min late; the local feeder is
// still polled on every poll (AR_POLL_LOCAL_MS, or AR_POLL_CLOUD_MS while
// the cloud is the source), so a feeder that returns is shown as fast as
// before.
#define AR_CLOUD_BACKOFF_CAP_MS (5UL * 60UL * 1000UL)
// ...and no cloud attempt starts sooner than this after the end of a FAILED
// one, whatever reset the backoff in between: a local feeder answering every
// other poll, a user's settings change, a Wi-Fi drop. Without it a flapping
// (or hostile) LAN host could reset the backoff on every other poll and
// bring the handshakes back every ~4 s. The cloud's own cadence: a failing
// cloud is never asked more often than a working one.
#define AR_CLOUD_MIN_GAP_MS     AR_POLL_CLOUD_MS
// The cloud request before its body (net/deadline_client.h): the request and
// every status and header line, timed from the moment connect() succeeds.
// DNS, the TCP connect (HTTPClient's 5 s) and the TLS handshake
// (AR_CLOUD_HANDSHAKE_S) are bounded on their own and do not eat it.
// HTTPClient's own header loop restarts its 12 s idle clock on every line
// and grows each line without bound, so a peer dripping header bytes could
// hold the feeder task and the TLS slot for ever. Past either bound every
// read fails and the GET returns an error. The body then has
// AR_FEED_CLOUD_BODY_MS of its own. Worst case for one attempt, slot to
// release: AR_TLS_ESSENTIAL_WAIT_MS 12 s + DNS (lwIP's own bound) + TCP 5 s
// + TLS 10 s + this 20 s + body 15 s = 62 s plus DNS.
#define AR_CLOUD_HEAD_MS        20000
#define AR_CLOUD_HEAD_MAX_BYTES 8192
// The TLS handshake itself cannot be wrapped (it runs inside connect()); the
// core's default bound is 120 s (NetworkClientSecure.cpp:41). Seconds.
#define AR_CLOUD_HANDSHAKE_S    10
#define AR_ENRICH_BODY_MS       10000
#define AR_ISS_BODY_MS          6000
#define AR_ENRICH_BODY_MAX_BYTES (64UL * 1024UL)
#define AR_LOGO_BODY_MS         15000
#define AR_TILE_BODY_MS         10000
// The essential feed waits this long for the TLS slot, which the map task
// hands over at its next tile boundary (one tile is at most AR_TILE_BODY_MS).
#define AR_TLS_ESSENTIAL_WAIT_MS 12000
// After yielding between tiles, the map task waits this long to get the slot
// back before it abandons the mosaic (a failure: the B2 backoff applies).
#define AR_MAP_TLS_REACQUIRE_MS  30000
// Review round 1 (security M3): bounds for the fetches other than the cloud
// feed, which has its own above. The TLS handshake (the core's default is
// 120 s) on the route, wx, logo and map clients, in seconds:
#define AR_TLS_HANDSHAKE_S       AR_CLOUD_HANDSHAKE_S
// The request and its status and header lines, timed from connect() (or
// from the GET on a reused map connection), for every fetch but the cloud
// feed's (net/deadline_client.h): HTTPClient's own header loop restarts its
// idle clock on every byte, so a dripping peer held the task for ever.
#define AR_FETCH_HEAD_MS         10000
#define AR_FETCH_HEAD_MAX_BYTES  8192
// A map tile arms its deadline at the GET (its connection is usually reused,
// so connect() is not called), so it also covers a fresh TCP connect and
// handshake.
#define AR_MAP_TILE_HEAD_MS (AR_HTTP_CONNECT_MS + AR_TLS_HANDSHAKE_S * 1000UL + AR_FETCH_HEAD_MS)
// HTTPClient's TCP connect bound when none is set (HTTPCLIENT_DEFAULT_TCP_
// TIMEOUT); the map, logo, route and wx clients use it. For the arithmetic.
#define AR_HTTP_CONNECT_MS       5000
// One map tile at its worst, every bound reached: the slot handed to the
// feed and taken back, TCP, TLS, headers, body. DNS is lwIP's own.
#define AR_MAP_TILE_WORST_MS (AR_MAP_TLS_REACQUIRE_MS + AR_MAP_TILE_HEAD_MS + AR_TILE_BODY_MS)
// The whole mosaic (code review round 1, M2): checked before each tile, so
// a degraded CDN cannot hold the optional slot for 15 x the tile worst case
// (16 minutes). Past it the fetch fails like any other and the B2 backoff
// applies. A healthy mosaic takes about 15 s.
#define AR_MAP_MOSAIC_MS     (4UL * 60UL * 1000UL)
// R2-C4: a feed that answers 200 with a body we cannot use is named on the
// panel, in the Overview status row: "FEED · <token>". The row has 121 px
// after the live dot; font_micro13 advances 7.8 px, so 15 characters fit and
// "FEED · " takes 7. Shared with WP-A2 (web) only through this constant.
#define AR_FEED_PANEL_TOKEN_MAX  8
// R2-C5: a cloud poll that finds the TLS slot held (in practice by the map,
// mid-mosaic) skips this many polls before it makes the holder yield. Every
// yield costs the map a torn-down session and a new handshake. One skipped
// poll is 16 s between fixes, inside AR_STALE_TRACK_MS (20 s): tracks stay
// solid. Asserted in logic/tls_policy.cpp.
#define AR_TLS_FEED_DEFER_POLLS  1

// --- first run and Wi-Fi provisioning (fix/first-run) ---
// Wi-Fi screen timings (logic/wifi_flow). The two timeouts are v7.2.6's
// unchanged; the retry exists because the core refuses a scan while the
// station is still connecting (esp_wifi.h: ESP_ERR_WIFI_STATE), and stopping
// a connect is asynchronous, so the first scan after a stop can still be
// refused. Six tries at 500 ms is 3 s, well inside the scan timeout.
#define AR_WIFI_SCAN_TIMEOUT_MS     12000
#define AR_WIFI_CONNECT_TIMEOUT_MS  15000
#define AR_WIFI_SCAN_RETRY_MS         500
#define AR_WIFI_SCAN_TRIES              6

// The app's own rejoin (rule 43, logic/wifi_rejoin). The core reconnects by
// itself only for "reconnectable" reasons (STA.cpp:66-92); after any other
// one -- an AUTH_FAIL from a router still booting -- nobody tries again. The
// first app attempt is FIRST after the drop, which leaves the core several of
// its own immediate retries (a NO_AP_FOUND scan is ~3 s); each later wait
// doubles to CAP. The cap bounds the recovery after the AP is back to about
// CAP plus a connect (HIL 30 passes at CAP + 60 s), and costs at most 20
// attempts an hour: a scan and an association each, no task and no TLS.
// HIL 30 and test_wifi_rejoin.cpp state 30 / 60 / 120 / 180 s literally.
#define AR_WIFI_REJOIN_FIRST_MS     30000
#define AR_WIFI_REJOIN_CAP_MS      180000
// Round 2 (both reviews' MEDIUM-1): associated with no address for this
// long (a DHCP server that was not up when the station associated, or a
// lost lease) ends the associated hold with WiFi.reconnect(), which drops
// the association and writes no config; the backoff paces any repeat.
#define AR_WIFI_REJOIN_ASSOC_CEIL_MS AR_WIFI_REJOIN_CAP_MS
// The boot's blocking connect (connectWiFiBlocking), unchanged since v6.
#define AR_WIFI_BOOT_CONNECT_MS     15000
// Disconnect reasons queued by the Network event task for loop() to print;
// more between two loop passes (the boot's blocking connect) are counted as
// lost, never overwritten in place.
#define AR_WIFI_DISC_LOG_SLOTS          8

// The Wi-Fi RX pool bound (rule 46, net/wifi_rxbound, logic/wifi_rxpool).
// Every received frame over 500 B holds one dynamic RX buffer until lwIP
// frees it; with the core's 32 buffers and CSI on (2,212 B each) the pool
// could take about 78 K of internal RAM in a burst, the likely shape of the
// TLS-session cliff. setup() initialises the driver before the core does,
// with the core's own overrides (WiFiGeneric.cpp:280-287) except these two.
// 24, not 16 (security review M-1; investigate-rx-blocks §8.5, which is
// private working notes, not published): the mDNS
// action queue (CONFIG_MDNS_ACTION_QUEUE_LEN, 16) holds one buffer per slot,
// so a full queue, benign or a LAN host's flood, pinned all 16. The pool must
// hold the queue plus AR_WIFI_RX_HEADROOM (net/wifi_rxbound.cpp
// static_asserts it against the real sdkconfig): 24 x 1,728 B is about 41 K
// of heap at the very worst, against 78 K.
#define AR_WIFI_DYN_RX_BUF             24   // the core: 32; at least 2 x rx_ba_win (8)
#define AR_WIFI_RX_HEADROOM             7   // mDNS in hand 2 + a feeder window 4 + the route 1
#define AR_WIFI_CSI_ENABLE              0   // the core: on (sdkconfig); frames 2,212 -> 1,600 B
// The core's overrides, copied, never changed (WiFiGeneric.cpp:281-286).
#define AR_WIFI_ARD_STATIC_TX_BUF       0
#define AR_WIFI_ARD_DYN_TX_BUF         32
#define AR_WIFI_ARD_TX_BUF_TYPE         1
#define AR_WIFI_ARD_CACHE_TX_BUF        4
#define AR_WIFI_ARD_STATIC_RX_BUF       4
// The driver's own state, read back to prove the bound is in force. Decoded
// from the prebuilt esp32s3-libs 3.3.10 objects (net/wifi_rxbound.cpp
// refuses to build on any other core: re-decode these first, and the
// verdict's layout check refuses a reading that does not fit).
//  * g_wifi_menuconfig (libnet80211 ieee80211_ioctl.o, 104 B): what
//    wifi_menuconfig_init() copies out of wifi_init_config_t.
#define AR_WIFI_MENUCONFIG_BYTES      104
#define AR_WIFI_MC_STATIC_RX            0   // <- cfg.static_rx_buf_num
#define AR_WIFI_MC_DYN_RX               4   // <- cfg.dynamic_rx_buf_num
#define AR_WIFI_MC_DYN_TX              16   // <- cfg.dynamic_tx_buf_num
#define AR_WIFI_MC_CSI                 24   // <- cfg.csi_enable; read by wDev_Rxbuf_Init
#define AR_WIFI_MC_AMPDU_RX            28   // <- cfg.ampdu_rx_enable
#define AR_WIFI_MC_BA_WIN              48   // <- cfg.rx_ba_win
//  * *pTxRx (libpp pp.o TxRxCxt, 960 B): the RX frame buffer length, 1,600
//    in .data, set to 2,212 by wDev_Rxbuf_Init() when CSI is on, and the
//    length wDev_IndicateFrame() asks esf_buf_alloc() for.
#define AR_WIFI_TXRX_BYTES            960
#define AR_WIFI_TXRX_RXLEN          0x3b8
#define AR_WIFI_RXLEN_NO_CSI         1600
#define AR_WIFI_RXLEN_CSI            2212
//  * g_eb_list_desc (libpp esf_buf.o, 11 x 20 B): one descriptor per buffer
//    type; type 7 is the dynamic RX frame. esf_buf_setup() stores
//    dynamic_rx_buf_num as its limit, and esf_buf_alloc_dynamic() refuses
//    a frame once in-use reaches it.
#define AR_WIFI_EB_DESC_BYTES         220
#define AR_WIFI_EB_DESC_STRIDE         20
#define AR_WIFI_EB_RXDYN_TYPE           7
#define AR_WIFI_EB_TYPE                 8   // u8: the descriptor's own type
#define AR_WIFI_EB_INUSE               14   // u16: buffers allocated now
#define AR_WIFI_EB_LIMIT               16   // u16: the most at once (0: none)
//  * g_lmac_cnt (libpp pp_debug.o, 192 B): 12 B of counters per type,
//    bumped by esf_buf_alloc_dynamic() on its two refusals.
#define AR_WIFI_LMAC_CNT_BYTES        192
#define AR_WIFI_LMAC_CNT_STRIDE        12
#define AR_WIFI_CNT_NOMEM               8   // u16: malloc failed
#define AR_WIFI_CNT_FULL               10   // u16: in-use at the limit (frame dropped)

// The internal-heap trap (rule 44, logic/heap_trap, svc/heaptrap). RC7's 24 h
// soak saw airradar_heap_min fall to 744, then 560, then 524 B, every 6-12 h,
// each time beside a route TLS fetch, and nothing measured could say what
// held the RAM. Release code: it prints sizes, task names, route paths and
// code addresses, never heap bytes, URLs or queries.
//
// The thresholds, re-derived with the trap's own cost (review round 1, M3).
// RC7's normal lows (the TLS handshake peak over a whole healthy day) were
// 26-27 K. The trap takes about 5.1 K of internal RAM at boot, before
// anything else -- measured on the linked ELF: 3,072 B sampler stack, about
// 350 B TCB, 1,111 B of statics (the failure ring and its lock, the dip
// machine, the hand-over rings and their end records, the print gate; RC8's
// one-slot hand-over was 815) and 631 B of IRAM hook, which on the S3 comes
// out of the same SRAM -- so the same handshake peaks at about 21.5-22.5 K
// (an estimate: HIL 32 b measures it at hour 1; RC8 measured 23,684 at hour
// 1). Its history, event log and table, eight snapshots and task scratch
// (about 18 K) are PSRAM.
//   * DIP_BYTES 16 K: 5.5-6.5 K under the new normal low, so normal running
//     never trips it, and far above the field lows (0.5-0.75 K), so a real
//     dip is captured on the way down while whatever is taking the RAM is
//     still alive. Lower would buy margin at the cost of capturing later.
//   * re-arm at DIP_BYTES + HYST_BYTES = 20 K: still under the new normal
//     low, so a dip that recovers to normal ends its episode.
//   * LOG_MIN_BYTES 20 K: under the new normal low, so a healthy panel prints
//     no "[heap] new min" line once it has run a few handshakes (24 K would
//     now sit above it and print on every healthy boot). A line means an
//     abnormal low.
// The TLS gate is unaffected: its floors (45 K free, 20 K largest) sit far
// below the ~148 K free and ~45 K largest block of a steady RC8.
#define AR_HEAPTRAP_DIP_BYTES      (16 * 1024)
#define AR_HEAPTRAP_HYST_BYTES      (4 * 1024)
// Within one episode the sampler captures again when free has fallen this far
// below the last capture, up to SNAPS_PER_DIP captures, so the heap state is
// also taken near the bottom. Only the first capture walks the task list
// (uxTaskGetSystemState scans every stack under the kernel lock, review M2);
// the deeper ones carry the event log, which names every task that started
// or ended since.
#define AR_HEAPTRAP_DEEPER_BYTES    (4 * 1024)
#define AR_HEAPTRAP_SNAPS_PER_DIP      3
// loop() prints "[heap] new min" for every new low of the minimum-ever
// watermark (airradar_heap_min) under this, and asks the sampler for one
// capture when the low is MIN_CAPTURE_STEP under the last one it captured
// (review M1): a dip too short for the sampler still gets a task list.
#define AR_HEAPTRAP_LOG_MIN_BYTES  (20 * 1024)
#define AR_HEAPTRAP_MIN_CAPTURE_STEP (4 * 1024)
// The sampler: one heap_caps_get_free_size() per tick, pinned to core 1 just
// above loop() (priority 1), so it preempts loop's own allocations and does
// not compete with core 0's Wi-Fi, lwIP and network tasks for the CPU it needs
// to run there. The stack is internal RAM; its buffers are PSRAM.
#define AR_HEAPTRAP_PERIOD_MS          1
#define AR_HEAPTRAP_CORE               1
#define AR_HEAPTRAP_PRIO               2
#define AR_HEAPTRAP_STACK           3072
// Failed allocations queued by the alloc-failed hook for loop() to print. A
// full ring drops the NEWEST record and counts it: the first failure of a
// burst is the one that names the cause. Each record carries PCS caller
// addresses (resolve with addr2line against the release ELF).
#define AR_HEAPTRAP_RING               8
#define AR_HEAPTRAP_PCS                5
// The sampler hands its records to loop() through small rings (logic/
// heap_trap_q). RC8 had one slot of each, and its soak lost the third of
// three dips 330 ms apart in one TLS session while loop() was still
// printing the second's capture (HIL 32 b). Eight captures can wait at
// once, in PSRAM (about 1.6 KB each), and eight end records. The first
// capture of each of EDGE_GUARANTEE episodes in a row is never crowded out:
// a deeper (or new-minimum) capture takes only a slot beyond those held for
// the edges still to come (review round 1, M-1: with one slot held, a deep
// first episode used three and left episodes 3 and 4 none). SNAP_SLOTS
// leaves four slots beyond the guarantee, so a lone deep dip, and the first
// two of four deep ones in a row, still get all SNAPS_PER_DIP captures; a
// deeper capture that finds no spare slot is counted apart from the losses
// (airradar_heaptrap_deeper_skipped_total, and on its end line). Q_MAX bounds
// every ring (each slot costs 4 B of internal RAM for its sequence number).
#define AR_HEAPTRAP_SNAP_SLOTS         8
#define AR_HEAPTRAP_END_SLOTS          8
#define AR_HEAPTRAP_SESS_SLOTS         4
#define AR_HEAPTRAP_EDGE_GUARANTEE     4
#define AR_HEAPTRAP_Q_MAX              8
// The hook runs on the failing task's own stack. With less than BT_MARGIN
// left below the stack pointer it records the free value and no callers
// (the unwinder's two frames need about 150 B past the hook's own 112 B);
// with less than READ_MARGIN it reads nothing at all, because even
// heap_caps_get_free_size is a call chain with frames of its own (review
// round 3, R3-L1). The rest of each figure is margin for a task that was
// already near its end.
#define AR_HEAPTRAP_BT_STACK_MARGIN    512
#define AR_HEAPTRAP_READ_STACK_MARGIN  256
// Tasks one snapshot can list (uxTaskGetSystemState refuses a smaller array
// outright). A configured panel runs about 25.
#define AR_HEAPTRAP_MAX_TASKS         40
#define AR_HEAPTRAP_NAME_LEN          16   // = CONFIG_FREERTOS_MAX_TASK_NAME_LEN
// The sampler's free-heap history (review H2): the last HIST_FINE samples
// (1 ms each), and HIST_COARSE buckets each holding the lowest of
// HIST_COARSE_STEP samples. A snapshot prints HIST_SHOW values of each:
// the last 128 ms in 8 ms steps and the last 2,048 ms in 128 ms steps.
#define AR_HEAPTRAP_HIST_FINE        128
#define AR_HEAPTRAP_HIST_COARSE       64
#define AR_HEAPTRAP_HIST_COARSE_STEP  32
#define AR_HEAPTRAP_HIST_SHOW         16
// The sampler's event log: every start and end of a network task, TLS grant
// and release, and web handler it sees (1 ms resolution). A snapshot prints
// the newest SNAP_EVENTS.
#define AR_HEAPTRAP_EVENTS            32
#define AR_HEAPTRAP_SNAP_EVENTS       12
// Console output is rate-limited and never blocks loop() (review H1): at
// most PER_PASS lines a loop pass and PER_SEC a second, each written only
// when the console can take it whole. A line the console has refused for
// STALE_MS is dropped and counted in airradar_heaptrap_overflow_total.
#define AR_HEAPTRAP_PRINT_PER_PASS     2
#define AR_HEAPTRAP_PRINT_PER_SEC     40
#define AR_HEAPTRAP_PRINT_STALE_MS  2000
// After the console says "no room", the gate does not ask again for this
// long: each availableForWrite() can sit up to 100 ms on the CDC TX lock
// behind another task's blocked write (review round 3, R3-L2). The stale
// clock keeps running, so a refused line is still dropped on time.
#define AR_HEAPTRAP_PRINT_BACKOFF_MS   50
// Once, from this long after boot, loop() prints the steady heap ("[heap]
// baseline": free, largest, blocks used and free) that a dip's block counts
// are read against (HIL 32 b; review round 3, code R3-L3). One heap walk.
#define AR_HEAPTRAP_BASELINE_AT_MS  600000
// ...at the first loop pass from then with no network task busy and no TLS
// holder, so it is not a handshake's low; after this much longer it is taken
// regardless and says "not idle" (review round 4, R4-L2).
#define AR_HEAPTRAP_BASELINE_GIVEUP_MS  300000
// Bench only: -DAR_HEAPTRAP_SELFTEST=1 builds a self-test that proves the trap
// fires (HIL 32 a). A release must never define it: release-build.sh refuses
// a build_opt.h that does, and no-diag-endpoints.sh fails a release ELF that
// carries its tag or its function. About AT_MS after boot, once no network
// task is alive, loop() allocates internal RAM in CHUNK steps until free is
// below TARGET, requests FAIL_BYTES (more internal RAM than exists), holds
// for HOLD_MS so the sampler sees the dip, then frees everything.
#ifndef AR_HEAPTRAP_SELFTEST
#define AR_HEAPTRAP_SELFTEST 0
#endif
#define AR_HEAPTRAP_SELFTEST_AT_MS        60000
#define AR_HEAPTRAP_SELFTEST_WAIT_MS      60000   // most it waits for idle tasks
#define AR_HEAPTRAP_SELFTEST_CHUNK         1024
#define AR_HEAPTRAP_SELFTEST_TARGET  (AR_HEAPTRAP_DIP_BYTES - 2048)
#define AR_HEAPTRAP_SELFTEST_HOLD_MS        100
#define AR_HEAPTRAP_SELFTEST_FAIL_BYTES (1024 * 1024)
#define AR_HEAPTRAP_SELFTEST_MAX_BLOCKS     192
#define AR_HEAPTRAP_SELFTEST_TAG   "[heap] selftest"
// HIL 32 (c): BURST_GAP_MS after (a)'s lines have all printed (time to read
// (a)'s /metrics), the bursts in heaptrap_print.cpp's kBursts, each after
// the previous has printed and the same gap; loop() prints nothing during
// a burst. Each dip is held until the sampler has its episode and capture,
// and released until the episode has ended, waiting at most BURST_WAIT_MS
// for either.
#define AR_HEAPTRAP_SELFTEST_BURST_GAP_MS  30000
#define AR_HEAPTRAP_SELFTEST_BURST_WAIT_MS    20

// --- first run and Wi-Fi provisioning: layout (review C-L5) ---
// Every overlay screen's close button: 52 px square (9.9 mm), its right edge
// 24 px in from the screen's, 22 px down.
#define CLOSE_BTN_S     52
#define CLOSE_BTN_DX    24
#define CLOSE_BTN_Y     22
// The text editor: a micro13 title, the field, then a strip between the
// field (ends y 124) and the keyboard (starts y 180) holding a hint and SKIP.
#define EDIT_TITLE_X    30
#define EDIT_TITLE_Y    30
#define EDIT_FIELD_X    28
#define EDIT_FIELD_Y    72
#define EDIT_FIELD_W    744                     // last column 771
#define EDIT_FIELD_H    52
#define EDIT_STRIP_Y    130
#define EDIT_SKIP_W     120                     // 22.9 mm by 8.4 mm
#define EDIT_SKIP_H     44
#define EDIT_HINT_X     EDIT_TITLE_X
#define EDIT_HINT_DY    11                      // an 18 px line centred on SKIP
#define EDIT_HINT_W     (EDIT_FIELD_W - EDIT_SKIP_W - 16)   // 608, 16 px short of SKIP
// Settings: every row's key is this wide and one line high, LONG_DOT
// (ui_settings.cpp mkRow). Here so the harness checks read the same number.
#define SET_KEY_W       148
// A card is 364 wide and gives its rows 364 - 2 x 14 pad - 2 x 1 border = 334
// (rule 26). The value takes what the key leaves, with 8 px between them:
// 334 - 148 - 8 = 178. It was 222, and every chevron row overflowed by 36.
#define SET_CARD_W      364
#define SET_VAL_W       178
#define SET_VAL_LBL_W   156                     // 19 micro13 columns; + 7 gap + 8 px chevron = 171
// A note under a key, below the rows (ABOUT's base-map credit): air above
// the key, and between the key and the wrapped text, which itself has no
// padding so its height is a whole number of 13 px lines.
#define SET_NOTE_PAD_TOP 10
#define SET_NOTE_PAD_GAP 4
// Four tabs on the title's line, between SETTINGS and the close button:
// 184 + 4 x 128 = 696, 28 px short of the close button at 724.
#define SET_TAB_X       184
#define SET_TAB_W       128
#define SET_TAB_H       52                      // 9.9 mm; same top and height as close
#define SET_TAB_BAR_W   (SET_TAB_W - 40)        // the selected tab's bar, its FORM mark
#define SET_TAB_BAR_H   3
// Each tab's page: two columns of cards, no scrolling. 380 px is what is left
// below the tabs once the footer is gone: 84 + 380 = 464, 16 px off the edge.
#define SET_PAGE_X      24
#define SET_PAGE_Y      84
#define SET_PAGE_W      (SCR_W - 2 * SET_PAGE_X)  // 752
#define SET_PAGE_H      380
#define SET_COL_GAP     (SET_PAGE_W - 2 * SET_CARD_W)  // 24: columns at x 24 and 412
// The Wi-Fi screen's button column, right of the list: RESCAN, OTHER, NEXT.
#define WIFI_BTN_X      610
#define WIFI_BTN_Y      112                     // level with the list's top
#define WIFI_BTN_W      160
#define WIFI_BTN_H      46                      // 8.8 mm
#define WIFI_BTN_PITCH  58                      // 12 px between buttons
// The coordinate editor's hint, between the fields (end y 148) and the keypad.
#define COORD_HINT_X    30
#define COORD_HINT_Y    172
// "SETUP n OF m": 16 px left of the close button, on the editor title's line
// (both are micro13), so on the three editor steps the two read as one row.
#define FR_CAP_DX       (CLOSE_BTN_DX + CLOSE_BTN_S + 16)
#define FR_CAP_Y        EDIT_TITLE_Y
