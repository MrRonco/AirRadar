# Testing and review

How AirRadar is tested, reviewed and released, what exists today, and the
plan to get from here to there.

The methodology is adapted from the one used for a Go web application the
same owner maintains. The principles carry over unchanged. Only the tools
change, because this is ESP32 firmware with a desktop harness and a static
web installer, not a server:

- **Nothing ships on a single author's word.** The builder never reviews its
  own work, and the owner approves every merge, tag, release and flash.
- **Every rule is enforced by a check where a check is possible.** A rule
  that matters gets a test, so breaking it fails CI instead of relying on
  someone remembering.
- **Test first.** A bug fix starts with a test that reproduces the bug.

[`CLAUDE.md`](../CLAUDE.md) carries the short, binding version of these
rules ("Testing and review (required)"). This file holds the reasoning, the
concrete gates and the adoption plan.

**Scope.** The v7 firmware under `firmware/AirRadar/`, the UI harness in
`desktop/`, the web flasher in `flasher/`, the release pipeline and the
documentation. The legacy v6 sketch at the repo root (`AirRadar.ino`,
`LGFX_Waveshare_7.h`) is a reference copy, so it gets no new work. It is
excluded from tests, coverage and compile gates for that reason. It stays
inside the secret scan, the repo-policy test and the licence checks, because
it is published like everything else.

---

## What runs today

Every check that exists is run by hand: there is no CI yet. This table is
what exists at v7.3.0 and how to run it. The rest of §4 is a target, and
[§4.14](#414-gate-summary) gives the status of each gate.

| What exists | Run it with | Read |
|---|---|---|
| Host unit tests under ASan + UBSan | `make -C tests/host test` | [§1](#1-current-state-v730), [§3](#3-host-side-unit-tests) |
| Coverage floor: 80% of lines per logic file | `make -C tests/host coverage` | [§4.3](#43-coverage) |
| Fuzzing: the tile path and the chunked decoder | `make -C tests/host fuzz-tile`, `make -C tests/host fuzz-chunked` | [§4.8](#48-fuzzing) |
| Repo policy, and the check's own tests | `tools/policy-check.sh`, `bash tests/tools/test_policy_check.sh` | [§4.11](#411-repo-policy-tests) |
| Secret scan | `gitleaks git .` | [§4.10](#410-secret-scan) |
| UI harness: renders and behaviour checks | `make -C desktop shots` | [§1](#1-current-state-v730), `desktop/README.md` |
| Browser tests: the console, then the flasher | `tests/web/run.sh`; `npm test` in `tests/web` | [§4.9](#49-web-flasher) |
| Release build, signed and hashed, with its ELF checks | `tools/release-build.sh` (it runs the `tests/release/` gates); `tests/tools/test_ota_sign.sh`, `tests/tools/test_release_out.sh` | [§1](#1-current-state-v730), [§5](#5-releases) |
| Hardware-in-the-loop checklist | By hand on the panel, recorded in [`hil/`](hil/v7.3.0.md) | [§6](#6-hardware-in-the-loop-checklist) |
| Review by a reviewer that did not build the change | The flow in §7.1 | [§7](#7-independent-review) |

**Planned and not built** ([§4](#4-ci-gates-target), [§9](#9-ci-runners),
[§11](#11-adoption-plan)): CI itself, lint, a compile gate with a warnings
baseline, size budgets, licence checks, the 32-bit test build, visual
baselines and repaint budgets, static analysis, the release workflow and the
advisory watch.

---

## 1. Current state (v7.3.0)

This is an honest snapshot. Its figures are from the v7.3.0 release tree,
RC11 (753bda5); the coverage figures were measured on 2026-11-27 over that
tree's logic, which the release commit does not change. v7.3.0 added the first real gates, from the
security review (§7), but every one of them runs **by hand on the owner's
Mac**. Nothing runs in CI yet. The v7.2.6 snapshot this replaces said "none"
in most rows.

| Area | Today | Gap |
|---|---|---|
| CI | **None.** There is no workflow: `.github/` holds `FUNDING.yml`, the issue forms (a bug form and a feature form) and a pull-request template, and nothing that runs. | Every gate below. |
| Unit tests | `tests/host/` builds `firmware/AirRadar/src/logic/` (plain C++17, no Arduino, FreeRTOS, LVGL or ArduinoJson includes) with a small single-header runner, `minitest.h`, under **ASan + UBSan** and `-Werror`. At v7.3.0 RC11 (753bda5): **585 + 44 tests, 0 failed checks**, 52 logic files, plus the vendored TJpgDec (`third_party/tjpgd/`, C, same sanitizers). It links OpenSSL 3's libcrypto as the oracle for the OTA framing. A second binary, `run_core`, links real firmware modules the logic suite cannot reach (`core/tracks.cpp` with `desktop/shim/`, and `net/feed_stream.h` with ArduinoJson 6.21.6 from the Arduino library folder), because the round-2 review's mutants survived exactly there. Since rc3 it also runs the production feed reader, `DeadlineStream` and `StreamByteReader` from `net/deadline_stream.h`, over a scripted client (`tests/host/net_shim/Client.h` carries the core's `Stream`/`Client` interface), so the budget stops and the no-over-read property are tested on the classes the device runs. Since rule 41 it also runs `net/http_body_client.h`, the cloud fallback's de-chunking reader, in front of that `DeadlineStream` (the shim's `Client` gained the core's `connect`/`stop`/`bool` members for it), and `net/deadline_client.h`, the cloud request's header deadline. That one runs under a copy of the core's header-reading loop, for which the shim's `Stream` gained `getTimeout()`. | No CI run and no 32-bit build (§4.2). Much of §3.1 is still `static` inside `svc/web.cpp` and `net/feeder.cpp` (the Host/Origin check, `htmlEscape`, `parsePlane`). |
| Coverage | `make -C tests/host coverage` (clang source-based) over **both** binaries, one merged profile. It reports every logic file plus `net/feed_stream.h`, `net/deadline_stream.h`, `net/http_body_client.h` and `net/deadline_client.h`, and `tests/host/cov_floor.sh` **fails the run** if any of them, or `tracksApplyPending` in `core/tracks.cpp`, is below 80% of lines. Measured 2026-11-27 (Apple clang, `xcrun llvm-cov`), 56 files: lowest `fs_plan.cpp` 96.67% of lines, then `map_sched.cpp` 97.12%; every `net/` reader 100% of lines, but not of branches (`feed_stream.h` 92.11%, `deadline_stream.h` 92.31%, `http_body_client.h` 92.86%, `deadline_client.h` 100%); `tracksApplyPending` 98.70%; total 99.63% of lines, 93.90% of branches. The floor gates lines only. | The rest of `core/tracks.cpp` (selection, dead reckoning) is reported per function but not gated: 51.7% of the file. |
| Browser tests | `tests/web/`: Playwright tests for the console (`console_csp`, `console_xss`, via `run.sh`) and the flasher (`flasher.test.mjs`, via `npm test`, Playwright pinned by lockfile). | Not in CI; no axe scan. |
| Release checks | `tests/release/no-diag-endpoints.sh` (no `AR_DIAG` endpoint and no `AR_HEAPTRAP_SELFTEST` self-test in a release ELF, and the heap trap linked; `test_no_diag_endpoints.sh` runs it against synthetic images), `heaptrap-iram.sh` (rule 44: the registered alloc-failed hook is IRAM-resident, its calls reach only IRAM or ROM three levels down, it loads no flash literal and its data is internal DRAM; `test_heaptrap_iram.sh` builds a fixture at the S3's addresses and shows it failing on each of eight planted faults), `ota-rollback-hook.sh` (the `verifyRollbackLater` override is linked), `net-task-flash.sh` (rule 45: only `netSpawn()` names `xTaskCreatePinnedToCoreWithCaps`, and every call it makes passes stack caps of exactly `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT` (0x804), read from the 8th argument's stack slot and proved from straight-line code, or the check fails (RC10; RC9's ELF fails it with 0x404), and every reference to the create inside `netSpawn()` (a call, a jump, a loaded address) must be one of those proved calls, with no `callx` there whose target is unproved (RC10 review round 1, L-1); `ar_net_task_entries` holds the six task entries, and nothing reachable from any of them is a flash, filesystem or NVS call, ROM functions and raw POSIX/VFS file calls included (path-based calls by exact name and the whole `esp_vfs_` family, with eight reviewed fd-based and socket names allowed and printed; ROM names by every alias and by a pattern that includes `dfu` and `secure_boot`, with six reviewed cache-line names allowed and printed; stdio's flush-all, `fflush`, `_fwalk_sglue`, `sync` and `fcloseall`, forbidden, and the atexit `stdio_exit_handler` an end of the walk); every `jx` in a closure is resolved through its jump table or the check fails, and each entry's count of unresolved `callx` sites is printed; `test_net_task_flash.sh` builds a fixture at the S3's addresses and shows it failing on each of twenty-seven planted faults, among them five stack-caps faults (PSRAM, `MALLOC_CAP_8BIT` alone, an internal create falling back to PSRAM, a caps word that is not a constant, a second create through a function pointer read from data), a `switch` case, a ROM call, `fopen`, `esp_vfs_open`, `access()`, `esp_vfs_utime`, `esp_rom_opiflash_erase_sector`, a ROM function in a callback table, a forbidden ROM alias, `rom_Cache_Suspend_DCache`, `dfu_updater_feed`, `fflush(NULL)`, `_fwalk_sglue`, `sync()` and an unresolvable computed jump, and on an `nm`/demangler line-count mismatch) `wifi-driver-layout.sh` (rule 46: `g_wifi_menuconfig`, `g_eb_list_desc`, `g_lmac_cnt` and `TxRxCxt` each defined once as data with exactly the size `config.h` gives, 4-aligned and wholly in internal DRAM, and `pTxRx` an absolute ROM word in DRAM, so a libs package with the same version string and a moved structure fails the release; `test_wifi_driver_layout.sh` shows it failing on fifteen planted faults) and `dns-clear-locked.sh` (rule 42: the core's `hostByName()` reaches lwIP's `dns_clear_cache()` only through the locked wrapper; it runs its own fixtures, `test_dns_clear_decode.py`, first). `tools/release-build.sh` runs `dns-clear-locked.sh` and `release-elf-gates.sh` (the other five, all of them every time) on every release ELF, refuses a `build_opt.h` with `AR_HEAPTRAP_SELFTEST` or `AR_DIAG`, and stops on any failure; `tests/tools/test_ota_sign.sh` (the signer, with throwaway keys); `tests/tools/test_release_out.sh` (`release-build.sh --out` refuses anything but its own output; a failing ELF gate and a bench-only `build_opt.h` each stop the release). `release-build.sh` runs the gates, not their fixture tests (heap-dip security review round 1, L3): before a release, also run `tests/release/test_net_task_flash.sh`, `test_heaptrap_iram.sh`, `test_no_diag_endpoints.sh` and `test_wifi_driver_layout.sh` by hand, so a change that weakens a checker is seen. | Run by hand. |
| UI harness | `desktop/` compiles the real `ui_*.cpp`, `theme.cpp`, `brandcolor.cpp`, `bezel.cpp`, `spark.cpp`, `state.cpp`, `tracks.cpp`, `units.cpp`, eight `logic/` files and `svc/net_services.cpp` against SDL2 and thin shims. It renders 9 scenarios and the settings, legend, time-zone, map and seven first-run screens (`--firstrun`), and the map credit (`--screen credit`, which checks that it is one line, its box, centring, clearance and contrast against values worked out from `config.h`; `--map` loads a real ground from `tintpreview.py --rgb565`), in a window or headless (`--shot`). `--check` drives the real screens through ten behaviour sequences (`wifi`, `coords`, `firstrun`, `feeder`, `keys`, `refuse`, `cloudcredit`, `tabs`, `banner`, `otanotice`) against a model of the core's station in `shim/WiFi.h`. It runs as a configured device with a password set; `--open-console` shows the no-password banner. `make shots` renders all 9 scenarios, the credit and the first-run screens and runs every check. | Output is **not deterministic**: `millis()` and `time()` are real clocks, so the clock card and any in-flight blip glide differ between runs. There are no baselines and no comparison. |
| Map preview | `firmware/tools/tintpreview.py` reads the provider block of `config.h` and runs `maptiles.cpp`'s RGB565 quantisation, tone, tint and lens arithmetic over real Esri tiles; `--selftest` checks the tone against the same hand values as `test_tile_provider.cpp`. | For JPEG, Pillow's decoder rounds YCbCr slightly differently from TJpgDec; no bezel. |
| Target build | Built on the owner's Mac with `arduino-cli` and exact pins: core 3.3.10, LVGL 8.3.11, LovyanGFX 1.2.25, ArduinoJson 6.21.6 and PubSubClient 2.8.0. Warnings are compared by hand with the baseline: the same 2 in `src/` as v7.2.6. | No CI compile. The pins are written out in three places and nothing checks that they agree. |
| Size | The v7.3.0 release build (RC11, 753bda5) is 1,755,499 bytes, about 55% of the 3 MB app slot (v7.2.6: 1,657,552). Globals 84,968 B. | No budget, so nothing notices growth. Static internal DRAM, the resource that actually runs out (rules 9 and 11), isn't tracked. |
| Static analysis | None. | cppcheck and clang-tidy with a baseline. |
| Hardware verification | Thorough but manual. It reads `GET /screen.bmp`, `/metrics` and `/api/stalls` on the owner's panel (`/api/heapwalk` now needs an `AR_DIAG` bench build). Each v7.3.0 work package listed HIL items with expected pass values for the RC soak, and v7.3.0 is the first release recorded in [`docs/hil/v7.3.0.md`](hil/v7.3.0.md). | The record is written by hand from the session's notes; nothing checks it against the items in §6. |
| Reviews | Two independent **design** audits (v7.2.4: 40 findings; v7.2.5: 31) and, for v7.3.0, the first independent **security** review: three passes (security, code, leak). The v7.3.0 reviewers were separate Claude Code review sessions that did not build the code, working to §7. This is not a third-party audit. The findings the documents cite by id are listed in [`security/v7.3.0-review.md`](security/v7.3.0-review.md). | Each v7.3.0 work package was re-checked by the same reviewers (§7.1) until nothing CRITICAL, HIGH or MEDIUM was open; what stays open is listed under v7.3.0 in [`HISTORY.md`](HISTORY.md#known-limitations-in-v730). |
| Releases | Since v7.3.0, `tools/release-build.sh` builds with host paths mapped out, signs the OTA image through `tools/ota-sign.sh` (`$AR_OTA_KEY`), runs the rule-28 component check and writes SHA-256 files. The binaries are committed to `flasher/` and attached to the GitHub release. | It runs on the owner's Mac, not in CI, so there is no provenance. The v7.3.0 release attaches the licence notices (`airradar-v7.3.0-licenses.zip`), which the BSD-2 clause in LovyanGFX requires for binary distribution, but no tracked script builds that archive. |
| Web flasher | Served by GitHub Pages from the **root of `main`**, so merging to `main` publishes the installer. Pages serves the installer (`flasher/`), the licence texts (`LICENSE`, `LICENSES/`) and a small root page, not the whole repo: a root `_config.yml` excludes the rest, and the policy rule `pages-scope` fails when a new top-level path is neither excluded nor allowed. Since v7.3.0, ESP Web Tools 10.4.0 is vendored with a `SHA256SUMS`, the page has a `<meta>` CSP, the images have published SHA-256 files, and `tests/web/` checks the page headless. | Not in CI, no axe scan. ESP Web Tools does not verify the image hashes itself. |
| Credentials | Nothing is compiled in. Wi-Fi, the Web & API password and the MQTT URI are entered at runtime and stored in NVS. `config.h` ships neutral defaults (0,0, `UTC0`, `adsb.local`). Since v7.3.0, the console refuses credential and network changes until a password is set on the touchscreen. The OTA signing key lives outside the repo; only its public half is committed. | NVS isn't encrypted, so anyone with USB access can read the credentials (§5.1). |
| Repo hygiene | `tools/policy-check.sh` enforces it (§4.11), including an out-of-repo identifier list. Every `docs/img/` image is a harness render at the demo location. The font headers no longer carry a host path. | The history was rewritten on 2026-11-28: real captures and personal values were removed from old commits, and every commit id from before that date changed. A copy cloned before then still holds the old commits, and a rewrite cannot recall it (`ROADMAP.md`). |
| Licences | `LICENSES/` holds a text for each bundled component, now including the vendored flasher bundle's. Fonts carry `SPDX-License-Identifier: OFL-1.1`; `flasher/index.html` has an SPDX header. | `firmware/lv_conf.h` and `firmware/tools/genassets.py` have no SPDX header. Nothing checks any of this. |
| Secret scan | gitleaks was run by hand over each v7.3.0 work package's commits. The one hit, a placeholder password in a curl example in a comment, was a false positive and is not in the integrated branch's history. | No full-history run recorded and nothing on push. |

---

## 2. Principles, adapted

### 2.1 Test-first, always

- Write the test, run it and watch it fail (RED), make the smallest change that
  passes (GREEN), then refactor.
- **Every bug fix starts with a reproduction.** Pick the cheapest layer that
  can reproduce it:
  1. a host unit test (logic, parsing, validation, arithmetic);
  2. a harness baseline or harness assertion (layout, state, invalidation);
  3. a policy or image test (repo content, the merged image, versions);
  4. if only the panel can show it (DMA, shake, touch, heap over hours), a
     **hardware-in-the-loop item** (§6), with the `/api/stalls` or `/metrics`
     reading that distinguishes broken from fixed, written down *before* the
     fix. This follows rule 27: a measurement only counts if the correct value
     is known in advance.
- Coverage: **at least 80% per file of the logic layer**, plus a total for the
  layer. Exclusions are listed and justified in §4.3.

### 2.2 Flaky tests are bugs

- The harness is the obvious source: the clock card reads the wall clock, the
  blip glide is driven by real `millis()`, and `--shot` waits with
  `SDL_Delay`. The fix is a frozen clock (§4.7), never a looser threshold or a
  retry.
- A fuzz run that finds something once and not again is still a finding. Keep
  the crashing input in the corpus.
- On hardware, something that works "most power cycles" is the GT911 address
  coin flip of rule 4: a product bug, not test noise.

### 2.3 What each layer can and cannot prove

| Layer | Faithful about | Blind to |
|---|---|---|
| Host unit tests | Arithmetic, parsing, validation, state machines, string handling | Anything 32-bit, Xtensa, FreeRTOS or timing, unless built for it (§4.2) |
| UI harness | Layout, typography, which objects exist, **how much LVGL invalidates** | DMA, MSPI contention, panel colour, touch, the real map |
| Target compile | That it builds with the pinned toolchain, warnings, section sizes | Behaviour |
| Flasher browser tests | Page, manifest, image layout, accessibility, CSP | Whether a real board boots the image |
| HIL checklist | Everything physical | Nothing physical, but it's manual and slow, so it's run per release |

This is the same split `desktop/README.md` describes, made into a policy:
**never accept a harness result as evidence about the panel, and never send
a layout question to the panel** when the harness can answer it in two
seconds.

---

## 3. Host-side unit tests

### 3.1 Extract a logic layer first

The tests need code that compiles without the platform. Today the testable
logic is mixed with I/O, so the first engineering step is extraction. It's a
refactor, so behaviour must not change, and every extracted function gets its
tests in the same change.

Rules for the layer (proposed home: `firmware/AirRadar/src/logic/`):

- No `Arduino.h`, `WiFi.h`, FreeRTOS, LVGL or LovyanGFX includes. ArduinoJson
  is allowed: it's header-only, it runs on the host, and testing the parsers
  against the **same pinned 6.21.6** is the point.
- **Plain C types in and out** (`const char*` plus a length, fixed buffers,
  ints, floats). Callers keep their `String` adapters. This matters because
  of rule 30: the `12,34` bug was caused by Arduino `String::toDouble()`
  semantics. A test written against the harness shim's `String` would be
  testing the shim, not the firmware. Where logic must use `String`, add a
  shim-fidelity test pinning the shim's behaviour to Arduino's for every
  method that logic relies on.
- No globals read inside the logic. State (`g_set`, `g_tracks`, the local IP
  for `hostAllowed`) is passed in. That is also what makes it fuzzable.
- The harness and the firmware compile the same files. Nothing is copied.

Candidates, in rough priority order (security and data integrity first):

| Logic | Lives in today | Why it is first |
|---|---|---|
| `numericArg`, `rangeStepValid`, `argBool`, hex validation in `handleApiSelect`, `apiCfgValidate` | `svc/web.cpp` (static) | User input. Rule 30 damaged live stored data. |
| `hostAllowed` and the Origin comparison in `authed()` | `svc/web.cpp` (static) | Rule 15, twice. The only CSRF and DNS-rebinding defence. |
| `htmlEscape`, `mqttUriRedacted` | `svc/web.cpp` (static) | XSS in the console; credential leak. |
| `mqttParseUri`, `mqttBuildClientId` | `svc/mqtt.cpp` (static) | Parses a user string that carries credentials. |
| `parsePlane`, `buildAltUrl`, `urlAuthority`, the dialect/filter selection in `fetchParse` | `net/feeder.cpp` (static) | Untrusted network JSON over plain HTTP on the LAN. |
| Callsign sanitising, `trimCopy`, route, weather and ISS parsing, the "only 200/404 sets `routeTried`" rule | `net/enrich.cpp` | Untrusted network JSON; ISS is plain HTTP on purpose, so it is MITM-able. |
| `logosIcaoFromFlight`, logo key | `net/logos.cpp` | A wire value becomes part of a URL (and, before v7.3.0, a file path). |
| `chooseZoom`, cache key (`AR_MAP_RECIPE`, rule 24), tint and lens arithmetic | `net/maptiles.cpp` | Rule 24 is a silent-forever failure. |
| `haversineKm`, `bearingTo`, `scopeToScreen`, `trackClass`, `trackPassesFilters`, `trackOnWatchlist`, `altColorRGB` | `core/state.cpp` | Already host-compiled by the harness, so they are cheap to test. |
| Track merge, dead reckoning, ordering, coasting count, lifecycle thresholds | `core/tracks.cpp` | The fresh/coasting/dropped state machine. |
| `tlsTryAcquire`/`tlsGateOpen` decision (heap free and largest block in, verdict out) | `core/state.cpp` | Rule 11. Pure once the heap figures are parameters. |
| Unit conversion, night-mode window (wraps midnight), range-commit debounce | `core/units.cpp`, `core/state.cpp`, UI | Display-only units contract; time windows wrap. |
| `brandRgbFor`, `fnv1a`, `hueToRgb`, sparkline ring buffer | `ui/brandcolor.cpp`, `ui/spark.cpp` | Cheap. Already host-compiled. |
| Time-zone table invariants | `core/timezones.h` | Every name must be inside `font_body18`'s subset (0x20–0x7E, 0xB0, 0xB7). An em dash renders as a box on the panel and looks fine everywhere else. |

### 3.2 Runner: doctest, built by a host Makefile

**What v7.3.0 actually built:** `tests/host/Makefile` with a small
single-header runner, `tests/host/minitest.h` (`TEST(name)` and `CHECK(...)`),
rather than doctest. It needed no vendored dependency and was enough for 132
tests. Moving to doctest stays open; it buys nothing until the libFuzzer
targets (§4.8) want to share objects with it.

**Recommendation: [doctest](https://github.com/doctest/doctest)** (MIT,
single header, vendored with its licence), built by a `tests/host/Makefile`
that reuses `desktop/shim/` and takes ArduinoJson from the same Arduino
library folder the firmware builds with. This is how the harness already
reuses LVGL.

Alternatives considered:

- **PlatformIO `native` + Unity.** This is the conventional embedded answer,
  and it is rejected here. It brings a second build system and a **second set
  of library pins** in `platformio.ini`, which would drift from
  `arduino-cli`'s, and the project's stated property is that the firmware is
  one `arduino-cli compile` away. The tests would run against PlatformIO's
  view of the libraries, not the ones the release is built from.
- **GoogleTest.** Capable, but it wants CMake or a prebuilt library, which
  the harness deliberately avoided ("no cmake, no second copy of LVGL"), and
  it adds nothing doctest lacks at this size.

doctest also composes with the rest of the plan: the same objects link into
libFuzzer targets (§4.8) and build under the sanitizers and coverage flags.

### 3.3 Regression tests owed to `CLAUDE.md`

Each non-negotiable rule was a real debugging session. Where a rule can be a
test, it becomes one, so the lesson can't be lost.

| Rule | Test |
|---|---|
| 14: a blank secret never overwrites | Extract the save decision (`apply(old, submitted) -> new`). Test that blank `pass`, `ppass` and MQTT password keep the stored values, and that a non-blank one replaces them. |
| 15: Host allowlist, then exact Origin | A table of Host/Origin pairs: `airradar.local.evil.com`, rebinding (`Host: evil.com` + `Origin: http://evil.com`), port suffixes, case, absent headers, the device IP. |
| 17: `vTaskDelete(NULL)` skips destructors | A policy check: in a function that calls `vTaskDelete(NULL)`, the enclosing scope must not declare a non-trivially-destructible local (start with `DynamicJsonDocument`, `String`, `HTTPClient`). A grep-level script first; clang-tidy later. |
| 18 and 29: counters and comparable counts | Every metric published on `/metrics` must be written somewhere (a policy check over `web.cpp` and the metric sources), and the `OF n` disclosure test compares the same population. |
| 20: `LV_INV_BUF_SIZE` overflow | Harness: the crowded scenario must never produce a full-screen flush after the first frame (§4.7). |
| 8 and 19: change-cache every write; z-order invalidates the parent | Harness: a static scenario must flush **zero** pixels on later ticks (§4.7). For the scope, paid by `desktop --check discraise`: the z-order is fixed at build, no new aircraft or ISS pass invalidates the whole disc, and nothing changing flushes 0 px inside it. |
| 22: every FATFS write shakes, so only the map cache writes | `tools/policy-check.sh` `fatfs-owner`, tested by `tests/tools/test_policy_check.sh`: outside `net/maptiles.cpp` and `net/fscache.*`, a filesystem or flash operation fails by file and line. It is a tripwire, not a proof (§4.11). `test_flash_gate.cpp`: the map's open waits 5 s after any earlier flash operation, and its chunks never wait. The v7.3.0 release candidates' route-flush schedule tests went with the route mirror. |
| 24: the cache covers the recipe | Changing `AR_MAP_RECIPE` must fail every file's trailer, and so must a style or tint constant (assert they all feed it). The key decides only the place (`test_cache_rec.cpp`). |
| 26: the content box subtracts the border | A harness assertion: `lv_obj_get_content_width()` of each card equals `CONTENT_W` in `ui_cards.cpp`. Comparing the constant with its own formula would prove nothing (rule 27); comparing it with what LVGL actually lays out does. |
| 28: the merged image uses `--flash-mode keep` | Image test: byte 2 of the merged image is `0x02`, and each component is byte-identical to the build output (§4.9). |
| 30: validate the whole string | `numericArg` with `12,34`, `1e5`, `--1`, `.`, `1.2.3`, whitespace, an empty string, and very long input. |
| Time-zone and font subsets | Every `kTimezones[].name` is inside `font_body18`'s ranges, and every `font_*.c` covers the codepoint range `CLAUDE.md` documents for it (parse its `Opts:` line). |

**Paid so far (v7.3.0):** rule 22's flash spacing (`test_flash_gate.cpp`) and
its FATFS owners (`fatfs-owner`, `tests/tools/test_policy_check.sh`; the
route-flush schedule it once tested went with the route mirror), rule 30 (`test_validate.cpp`,
including the `12,34` table) and rule 14 for the MQTT URI and the Web & API password
(`test_validate.cpp`). The `Sec-Fetch-Site` part of the web guard is tested
(`test_web_policy.cpp`), but rule 15's Host and Origin comparison still lives
in `svc/web.cpp` and is owed. Rule 28's image check runs inside
`tools/release-build.sh` rather than as a separate test. The rest of the table
is still owed.

Rules 31-38, 41 and 42 arrived with their tests:

| Rule | Test |
|---|---|
| 31: confirm OTA only after it has run | `test_ota_confirm.cpp`; `tests/release/ota-rollback-hook.sh` checks the override is linked |
| 32: signed-image framing | `test_ota_frame.cpp` (OpenSSL oracle: valid at many chunk sizes, wrong key, unsigned, truncated, tampered); `tests/tools/test_ota_sign.sh` |
| 33: no inline handlers under the CSP | `tests/web/console_csp.test.cjs` |
| 34: the request gate | `test_req_gate.cpp` (including a Content-Length that wraps 32 bits, the peek/FIONREAD race: an empty peek is never a truncated head, and the `reqGateAvail` clamp); `test_req_gate_fuzz.cpp`, whose differential fuzz also varies the FIONREAD count |
| 35: provider placeholder | `test_tile_guard.cpp` |
| 36: streamed feed, no cloud on a bad body | `test_feed_stream_json.cpp` (the real parser and filter: 0 to 2,000 aircraft, every truncation, no over-read), `test_feed_stream.cpp`, `test_feed.cpp` |
| 37: a cache file proves what it holds | `test_cache_rec.cpp` (the map trailer; the logo-header and route-load tests went with those tiers in v7.3.0) |
| 38: format only an erased partition | `test_fs_plan.cpp` |
| 41: cloud over HTTP/1.1, de-chunked; a failing cloud backs off | `test_http_body.cpp` (framing: Content-Length digit by digit, chunked only, codings and length-plus-chunked refused; the decoder: extensions, trailers, CRLF everywhere, the size-line and trailer bounds, sizes that would wrap 32 or 64 bits, the limit on the sum, truncation and a split at every byte, nothing read past the terminator); `test_http_body_fuzz.cpp` (differential against a plain reference decoder, 40,000 seeded mutants; also the `fuzz-chunked` oracle); `test_http_body_client.cpp` (run_core: a chunked feed through the production `DeadlineStream` and parser in every segmentation; the byte cap and the idle deadline count decoded bytes; faults and an early close are failures); `test_cloud_gate.cpp`: 8 s doubling to 5 min, and 7 attempts in the first 10 min. The exponent resets on a cloud success, on a feeder that answers (but not on its 404/500), on a user kick and while Wi-Fi is down. The spacing floor survives every reset, including a local feeder flapping every 2nd, 3rd or 4th poll and a kick on every poll, and there is no floor after a success. The pass plan is `cloudPassPlan`. Exactly one failure count per failed attempt, with its reason. The R2-C5 deferral and an unformable query are untouched. All of it holds across the `millis()` wrap, including a 49.7-day-old floor. `test_req_deadline.cpp` and `test_deadline_client.cpp` cover the header phase. In run_core, the production `DeadlineClient` reads a peer that drips a byte every 100 ms, through copies (pinned to core 3.3.10) of `HTTPClient::connect()` and `handleHeaderResponse()`'s loop. The deadline starts when `connect()` succeeds: after a 15 s connect and handshake, an 8 s response still succeeds, and a drip is cut within 200 ms of `AR_CLOUD_HEAD_MS` after the connection. A plain client is still held after an hour. A flood with no newline stops at exactly `AR_CLOUD_HEAD_MAX_BYTES`. `test_http_body.cpp` refuses a framing header with an embedded NUL. The once-per-change log of an unformable query is in `test_cloud_gate.cpp`. `test_metrics_names.cpp` checks the `airradar_cloud_last_failure` reasons |
| 42: a raw lwIP call holds the TCPIP core lock | `test_core_lock.cpp` (against a model of the 3.3.10 lwIP port, which first shows the bare RC5 call tripping the model's assert: the lock is taken around the call, never taken twice by a holder, including a nested run, and not touched before the lwIP thread exists; and `coreLockRedirectMissing()`, the stale-build detector). `tests/release/dns-clear-locked.sh` on the linked ELF (`dns_clear_locked.py`): (1) the four port functions, `ar_dns_clear_cache_bare()` and the wrapper are straight-line: their decode tiles their `nm -S` size with allowlisted instructions only, no branch, jump, loop or conditional move, and `retw` only at the end, so each has one path; (2) each makes exactly its calls (the port's lock and query calls; `dns_clear_cache()` alone; `coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare)` then `ar_dns_note_clear()`), and the table holds the port functions in order; (3) over the whole image, no call or jump encoding anywhere targets the bare helper or `dns_clear_cache()` except the one in the helper, and no loaded byte holds either address except the wrapper's literal and `.eh_frame` (a pattern inside an instruction that a recursive-descent decode from every function entry and C++ landing pad, `xtensa_stream.py` and `eh_frame.py`, and objdump's listing both hold is ignored and counted, unless a word stored in the image, outside the stream's own instruction bytes, points into the middle of that straight run, and nothing is ignored if the exception tables cannot be read or found (indirect or unknown pointer encodings, 64-bit records, unknown CIE augmentations or versions, no `__eh_frame` symbol at all, or more than 1 MiB of records, against about 87 KB today); everything else still fails, which still stops about one build in 35-50 on an unproven pattern in a literal pool or a jump-table case. The decode assumes, without proving it, that an instruction that can fall through, a call included, is followed by an instruction: data after a call that never returns, reached by no recorded path, would hide a real call, and hand-written assembly is the only realistic source. `tests/release/test_dns_clear_decode.py`'s synthetic fixtures, run by `dns-clear-locked.sh` before every check, include a real call after an alignment pad that objdump's listing shows mid-instruction, a jump-table case and a landing pad after a non-returning call, and pin that assumption in its two forms: a call reached by no recorded path, and one named only by a table word inside the function's own bytes, which the decode reads as code and so cannot veto. Every one-token checker mutant that the security review ruled as loosening the check fails them, as does every exception-table rejection and veto-scope mutant; the review's surviving mutants are ones it ruled equivalent or only stricter); (4) `hostByName()` calls the wrapper and resolves through `ar_lwip_getaddrinfo_counted()`. Not caught statically: an address computed at run time, or a call into the middle of a function; both need code written to defeat the check. `tests/release/test_dns_clear_locked.sh` (by hand, about ten minutes) builds the real sketch and every source mutant in `tests/release/dns_clear_mutants.py` (both reviews' and the builder's), and requires `ok` for the real build, FAIL for every mutant, and FAIL with a STALE hint for a reproduced stale Network object. The check is tied to 3.3.10's `hostByName()` by its mangled name and will fail closed on a core bump that changes or fixes that function: expected, and the cue to re-read it (rule 42). The check does not read `coreLockRun()` itself (it has real control flow); `test_core_lock.cpp` does, and `release-build.sh` runs the host suite before it compiles and refuses to release on any failure. `release-build.sh` builds `--clean` and runs the ELF check; `firmware/BUILD.md` chains it before every upload. `tools/policy-check.sh` `core-lock` (the redirects and their targets in source). `src/net/dns_lock.cpp` refuses to compile without the defines, in a clean build only. On the device, `airradar_dns_redirect_missing` and a serial warning flag a stale build once weather has arrived. HIL item 28 |
| 43: the app rejoins the stored network on its own | `test_wifi_rejoin.cpp`, against a model of the 3.3.10 station and an access point whose authenticator answers after its beacons: the model first reproduces RC6 (no app rejoin, one `AUTH_FAIL`, still offline an hour later), then the rejoin brings the router-restart and power-cut cases back within 240 s of the AP answering, over a sweep of outage lengths and authenticator lags, with no `begin()` while associated or up. The schedule is checked literally (30, 60, 120, then 180 s), as are the constants HIL 30 quotes; no attempt without a stored SSID, while up, while associated, or while the Wi-Fi screen owns the station, and the wait restarts at 30 s after a hold; reset on connect; the boot's failed connect counts as the first attempt; the millis() wrap. `wifiFlowOwnsStation()` (a flow in flight, the list, its own editor). Round 2: a DHCP server that answers after the AP leaves an association addressless, and the ceiling's `WRJ_RECONNECT` (never `WRJ_BEGIN` while associated) recovers it within 240 s; the ceiling is continuous association. Round 3: the reassociate schedule is checked against a station that does what `WiFi.reconnect()` does, dropping the association for a pass before it associates again, and is flat, one `WRJ_RECONNECT` 180 s after **each** association (the round-2 test held the station associated through its own reconnect and checked 180, 60, 120, 180 s, a state the device cannot reach; the mutant that keeps the association across the drop reproduces exactly that wrong schedule and fails); the link coming up ends an addressless association, so a later lease loss starts a fresh 180 s ceiling (fails at 30 s with `inAssoc` left set in `pollUp`). Round 4: the flat schedule holds even when no pass sees the station unassociated between two reconnects (`WRJ_RECONNECT` ends the association itself; failed on de6ea53 at 60, 120, 180 s), and a station that drops after the reconnect and stays unassociated gets `WRJ_BEGIN` 30 s after it; no DOWN or UP report for a first provisioning; `wifiCoreConfigMatches()` over `wifi_config_t`'s 32- and 64-byte fields, with and without a NUL. Not host-tested: `net/wifi_link.cpp`'s event hook, ring and printing, and its choice of `WiFi.reconnect()` or the `begin()` fallback, and the reassociate line's `next 180 s after it reassociates`; that `netServicesStart()` runs at the first link. HIL item 30 (7) and (d) |
| 44: the heap trap is release code; its hook runs where nothing else may | `test_heap_trap.cpp` (30 tests), `test_heap_trap_ctx.cpp` (22) and `test_heap_trap_q.cpp` (18), each first shown failing against stubs (`test_heap_trap_q.cpp` against a stub that reproduces RC8's one-slot hand-over, which loses exactly the soak's dip #3 and counts overflow 2, and its round 1 additions against a stub of round 0's one-slot edge reserve, which loses the third and fourth episodes after a deep first one): the dip episode (RC7's soak lows never trip it, the 744 B replay does, one episode per crossing, re-arm only above threshold + hysteresis, deeper captures and their budget, millis() wrap, the sampler's lowest-ever sample), the slot rule that counts a lost capture, the hand-over rings and `heapTrapOnEvent` (run with the real dip machine and print gate: 4 back-to-back episodes lose nothing, 8 shallow ones wait and a 9th loses its capture and its end, counted, a deep first episode followed by three shallow ones loses nothing, four deep episodes all keep their edges and their skipped deeper captures are counted apart from overflow and on the end line, the soak's three dips in one TLS session lose nothing, captures print in the order taken and an end record never before its own captures -- also when the edge capture is taken late, and when the next capture arrives while an end record is half printed -- a record published while loop() scans the rings waits for the next scan, the spare-slot count (free slots beyond the next edges), a lone deep dip still gets three captures, every loss path moves the overflow counter (including a min capture that finds only slots held for edges), no PSRAM captures nothing and loses nothing, ring indices and sequence numbers across the wrap), the failed-allocation ring (order, a full ring drops the newest and counts it, the hook's ring-full precheck agrees with the push, index wrap, a record that could not read the heap says why and carries no value), the caller PC fix-up, name truncation, the new-minimum log, its capture request (none for a dip the sampler already captured) and the unseen-dip counter (tracked every pass, so an old episode cannot hide a short dip), the non-blocking print gate (per-pass and per-second budgets, a line waits while the console cannot take it whole and is dropped and counted after 2 s, a budget wait never ages towards a drop, no host connected never waits, the console probed at most once a pass, never for a line the budget refuses, and not again after a refusal for 50 ms, or twice a slow probe's time, counted from when the probe returned, while the stale clock runs on; each written line charged its ring header and alignment), the free history (newest-aligned groups of 8 and 128 samples, and the time they really spanned, across a late tick and the millis() wrap), the event log (task start/end, TLS grant/release with the holder's name, web routes, oldest first, wrap) and its last-start/end table, which 80 feeder and web records cannot scroll the ISS start out of, the pending new-min line merge (keeps its largest block and its `min #K` promise), the hook's stack test (read and unwind, read only, or nothing below 256 B) and the records it makes, the `[heap] baseline` line and its wait for an idle moment, a merged new-min line printing its largest block as `n/a`, the `dip over` record with its history, the deeper capture that reads no block counts, the per-TLS-session low, every console line including the snapshot's block, history, event and TLS-holder lines, the route table (fixed literals; `/api/heapwalk` is not one of them) and that no query string reaches the console. `tests/release/heaptrap-iram.sh` on the linked ELF and its fixture test (above); it FAILED on round 1's first build (the `"isr"` and `"?"` literals) and fails that saved image still. `tests/release/no-diag-endpoints.sh` rejects the self-test's tag and its `selfTestRun`/`selfTestLoop` symbols and requires `airradar_heap_dips_total`; `test_no_diag_endpoints.sh` shows each case failing, the `both` case with the metric present. Not host-testable: the sampler's period and cost, the capture's and the walk's cost, the stack high-water mark, the hook in an ISR, the CDC driver's real `availableForWrite()`. HIL item 32 |
| 45: a network task's stack is internal RAM, never PSRAM, and it never touches flash; at most two are alive | `test_net_reap.cpp` (16 tests) and `test_net_cap.cpp` (13), each first shown failing against stubs (a reaper that deleted on the park flag alone, which the model run caught deleting 5,877 tasks that were not yet suspended, and a first-asker-wins cap, which starved routes behind a slow ISS task and counted every ask as a deferral). Reaper: a task is deleted only when it is parked and suspended, exactly once; one that never parks is reported once at 5 min and never deleted, and its kind stays taken; every start is counted once, so started = reaped + alive (RC10; it replaced RC9's fallback counter), and the alive count that closes that sum on the device, through a stuck task and a parked one, and every refused create counted once with the kind left free (RC10 review round 1, L2 and L-4, first shown failing against stubs); the millis() wrap; a 2,000 s model of six kinds with random fetch times and preemption between the flag and the suspend. Cap: the feeder is never deferred; one optional task at a time, a parked one included; one deferral counted per spawn, not per ask; the oldest live want wins whoever asks first; a want that stops asking loses its place after `AR_NET_WANT_TTL_MS`; ties; the wrap; ISS outliving its own period cannot starve routes; five busy kinds share the slot round robin with a bounded wait. Review round 1, each first shown failing against stubs: a want stamped after the asker keeps its place and its single count (it was dropped, 3 counts for 2 wants); a reported stuck task stops counting against the cap but its kind stays busy, at most one relieved at a time; the map's own threshold sits above its mosaic deadline plus a tile's worst case; `netReapMaySpawn()` refuses a second optional task. Round 2, first shown failing: a spawn stamped after the reaper's `now` (a tap handler's route) is not stuck, not relieved and still blocks a second optional task, across the wrap (N1); `test_wx_retry.cpp` (5): weather asks again soon after any non-answer, failures from 60 s doubling to the 15 min cadence (round 3, N6), a lost TLS race and a task that could not be spawned (N5) always 30 s without touching the backoff, an answer resetting it (N2). `tools/policy-check.sh` `stdio-redirect` (round 3, R3-2) forbids `freopen`, `esp_log_set_vprintf`, `dup2` and `fdopen` in every firmware source, each case shown failing in `test_policy_check.sh` first. `test_metrics_names.cpp`: the nine `airradar_net_*` series (RC10 round 1 added `airradar_net_tasks_alive` and `airradar_net_spawn_failed_total`, round 2 `airradar_net_spawn_heap_shut_total`, round 3 the gauge `airradar_net_spawn_heap_shut`, each first shown missing), with their TYPE lines, against `svc/web.cpp` and the `/metrics` table in `docs/WEB_CONSOLE.md` (the README's until v7.3.0), and no other name under the prefix. `tools/policy-check.sh` `net-task-owner` and `net-tls-bounds`, each shown failing in `test_policy_check.sh`. `test_map_sched.cpp` (4 more): a deferred map fetch or prefetch neither backs off nor arms a retry, reads no flash while it waits, spawns on the first pass the cap allows, and the cap is not asked when nothing is to be fetched. `tests/release/net-task-flash.sh` on the linked ELF and its fixture test (above). `test_net_stack.cpp` (5, RC10), first seen failing on RC9's e3a58ec (two creates, `MALLOC_CAP_SPIRAM`): `net/net_tasks.cpp` makes one create call, its caps are exactly `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`, no other `MALLOC_CAP_` name is in its code, and its one delete is `vTaskDeleteWithCaps`; a third test shows the source probe seeing RC9's shape. Round 1 (L-2, L-3), first seen failing on 40fe440: `tlsGateOpen()` uses `netSpawnHeapOk()`, which passes `AR_NET_TASK_INTERNAL_B` to `tlsSpawnHeapOk()`, and the ISS spawn asks `netSpawnHeapOk()` between its cap ask and its one `netSpawn()`. `test_spawn_heap.cpp` (8), first shown failing against a stub that ignored the cost: the task costs 13,168 B; free and the largest block each need the floor plus that cost, to the byte, with no wrap; and over a grid of heaps, every spawn loop lets go passes the task's own gate with its stack taken, where the old check let through some that did not. Round 2 (R2-L2), first shown failing against a stub that counted nothing: `heapShutNote()` counts a run of a thousand refusals as one episode, keeps an episode open through open asks inside `AR_NET_HEAP_SHUT_HOLD_MS`, ends it only after a full hold and counts the next, stays bounded when the verdict flips every pass for an hour, and measures the hold across the `millis()` wrap. Round 3 (R3-L1, I-R3-3), first shown failing against the round 2 logic: a shortage that lasts counts again at each refusal a full hold after the last (a route walk refused every 9 s for 10 minutes counts each one; exactly at the hold it counts, a millisecond short it does not), and the `lastShut` gauge follows the latest verdict, not the episode; `test_net_stack.cpp` holds `netSpawnHeapOk()`, which the gate and the ISS both ask, to note every verdict through it. Not host-testable: `eTaskGetState()` itself (read from the shipped `libfreertos.a`), that `xTaskCreatePinnedToCoreWithCaps()` hands its caps to `heap_caps_malloc()` for the stack (read from the same library), the internal RAM a task costs (HIL 33(a)) and what a stack's memory does to the panel DMA (HIL 33(b)). Not caught by the ELF check, so proved by reading the code in review: a virtual call on an object built outside the closure (`Serial`, the `WiFi` singleton), any callback registered by loop() and called from a task (security review round 2, R2-4, reproduced with a stored `nvs_set_u8`), a pointer two data levels down, a computed address; the printed `callx` count per entry is the cue to look. HIL item 33 |
| 46: the Wi-Fi RX pool is bounded at boot, and nothing re-initialises Wi-Fi | `test_wifi_rxpool.cpp` (16 tests), first shown failing against a stub (58 failed checks) and its round 1 additions against stubs (18): the plan keeps the core's five overrides and sets 24 buffers and CSI off; each field is read from its decoded offset, and a short or null source is no reading; the verdict names each way the setting can fail to take, and turns `dyn` on the core's own 32 (a later re-init); nothing is read after a failed init, and `pTxRx` must be 4-aligned and wholly in internal DRAM; the pool clears the mDNS queue plus the headroom; every `/metrics` state is always listed; the statistics' peak, ticks at the limit and 32-bit refusal counts, across a 16-bit wrap and a re-init's reset. `test_metrics_names.cpp`: the seven series, their types and their rows in `docs/WEB_CONSOLE.md`. `tests/release/wifi-driver-layout.sh` on the linked ELF (the four driver symbols at the sizes in `config.h`, 4-aligned, in DRAM; `pTxRx` a ROM word), with `test_wifi_driver_layout.sh` (fifteen planted faults, plus a missing ELF and a missing nm). Policy `wifi-no-deinit`. On the panel: HIL 34 |

---

## 4. CI gates (target)

Every gate blocks on `main` once it exists. Until a gate exists, its check is
done by hand and the result is stated in the PR or merge message.

### 4.1 Lint

- **actionlint** for workflows and **shellcheck** for any shell script.
- **ruff** for `firmware/tools/*.py` and any Python CI helper.
- **clang-format** only for new files under `logic/` and `tests/`.
  Reformatting the existing ~10,600 lines would bury every real diff in
  `git blame`, so the rest of the tree stays as it is.

### 4.2 Host unit tests with sanitizers

- Build the tests with `-std=gnu++17 -Wall -Wextra -Werror` for first-party
  code only.
- Run the tests under **ASan + UBSan** (`-fsanitize=address,undefined
  -fno-sanitize-recover=all`), so undefined behaviour fails the run instead of
  printing a warning.
- **Also run a 32-bit build** (`-m32` on the Linux runner). The target is a
  32-bit Xtensa where `long`, `size_t` and pointers are 4 bytes, and host-only
  64-bit tests hide width bugs. If `-m32` proves impractical, the fallback is
  `static_assert`s on every width assumption in the logic layer.
- The harness itself is also built and run once under ASan + UBSan in CI. It
  executes the real UI code against LVGL, so it catches out-of-bounds access
  in `ui_*.cpp` that no unit test reaches.

### 4.3 Coverage

- Use clang source-based coverage (`-fprofile-instr-generate
  -fcoverage-mapping`, `llvm-cov report`). Clang is needed for libFuzzer
  anyway.
- **At least 80% line coverage per file of `logic/`**, plus a total for the
  layer. The threshold lives in a checked-in file (`tests/host/cov_floor.sh`),
  and lowering it is a reviewed change with a stated reason. The same floor
  holds `net/feed_stream.h`, `net/deadline_stream.h` and `tracksApplyPending`,
  which `run_core` reaches.
- Excluded, with reasons:
  - `hal/` (hardware only; covered by HIL);
  - `ui/ui_*.cpp` (covered by visual baselines, where line coverage would
    measure the wrong thing);
  - `svc/heapwalk.cpp` (an ESP-IDF heap walker with no host equivalent);
  - `src/assets/` (generated data);
  - network task bodies (I/O shells; their decisions move into `logic/`).

### 4.4 Target compile

Use `arduino-cli` on a hosted Ubuntu runner, so CI builds exactly what the
owner builds:

1. Install `esp32:esp32@3.3.10` and the four libraries at their exact pins,
   read from **one pin file** (proposed `ci/pins.env`). The docs-sync test in
   §4.11 checks `BUILD.md`, `README.md` and `THIRD-PARTY-NOTICES.md` against
   it.
2. Copy `firmware/lv_conf.h` beside the lvgl folder (the step everyone gets
   wrong, so CI does it on every run).
3. Compile with the FQBN from `BUILD.md`, `--warnings all` and
   `--export-binaries`.
4. Cache `~/.arduino15` and the library folder, keyed on the pin file.

**Warnings as errors, where feasible.** `-Werror` through `arduino-cli` also
applies to the core and the libraries, whose warnings aren't ours to fix. So
CI filters the compiler output down to warnings in `firmware/AirRadar/` and
fails on any warning that isn't in a checked-in baseline. The baseline starts
at whatever exists today and only ever shrinks. The host build (§4.2) is
already `-Werror` for the same first-party files.

### 4.5 Flash and RAM budgets

Read the ELF with `xtensa-esp32s3-elf-size -A` (shipped with the core) and
the app `.bin` size. A checked-in `ci/size-budget.json` holds a limit for:

| Metric | Why |
|---|---|
| App image bytes vs the 3 MB OTA slot | An image that doesn't fit can't be installed over the air. |
| Flash text + rodata | Growth trend. |
| **Static internal DRAM** (`.dram0.data` + `.dram0.bss`) | Internal SRAM is the scarce resource. Every static byte comes out of the heap that `AR_TLS_HEAP_FLOOR` (45 KB) and `AR_TLS_BLOCK_FLOOR` (20 KB) protect (rules 9 and 11). |
| IRAM | Tight on the S3; overflow is a link failure, so catch it early. |

The rules:

- CI fails when any metric exceeds its budget.
- The budget is set at today's value plus a stated headroom.
- Raising a budget is a reviewed change with a reason, for example "LVGL
  feature X, +6 KB DRAM, measured heap_min on the panel afterwards: …".
- CI posts the delta against `main` on every PR.

Runtime heap (free, minimum, largest block) can't be measured in CI. It's an
HIL item (§6).

### 4.6 Static analysis

- **cppcheck** over `firmware/AirRadar/src/` (excluding `assets/`) with
  `--enable=warning,performance,portability`. It doesn't need a compile
  database, so it also covers `net/`, `svc/` and `hal/`, which don't build on
  a host.
- **clang-tidy** over everything the host Makefiles compile (logic, core,
  UI), using a generated `compile_commands.json`. Start with
  `bugprone-*`, `clang-analyzer-*`, `cert-*` (selected) and `performance-*`.
- **Baseline:** today's findings go into a checked-in suppression file, each
  with a one-line reason. New findings fail CI. The baseline is worked down
  over time and never grows without review.

### 4.7 Visual baselines and repaint budgets (the harness)

This is the embedded version of "visual regression in a pinned container".
The harness already renders the real UI, so it only has to be made
deterministic and compared.

1. **Freeze time.** Add a harness flag (for example `--epoch <unix>`) that
   fixes `time()` and drives `millis()` from a counter advanced by the
   render loop instead of the wall clock. The `--shot` path then steps a
   fixed number of ticks instead of sleeping. The scenarios already compute
   ages relative to `millis()`, so they keep working.
2. **Fix `make shots`** to cover all `SCN_COUNT` scenarios (it currently
   skips the eighth). Add the four settings tabs (`--tab`),
   the legend, the time-zone picker, and `--imperial` for the screens that
   show units.
3. **Render in a pinned container image** (the compiler, SDL2 and the LVGL
   checkout at 8.3.11, referenced by digest). LVGL rasterises in software
   from the committed font data, so output should be bit-exact. The
   comparison threshold therefore starts at **zero differing pixels** and is
   loosened only if a measured, explained source of variation appears.
4. **Baselines are PNGs** converted from the BMPs, stored under
   `desktop/baselines/`. They are regenerated **only** through an explicit
   `workflow_dispatch` input, and are reviewed and leak-checked (§7.3) before
   they're committed. A failing comparison uploads expected, actual and diff
   images as artefacts.
5. **Repaint budgets.** These test what the harness measures faithfully:
   LVGL's own invalidation. Count flushed pixels per tick in the harness's
   `flush_cb`:
   - a scenario with nothing changing must flush **0 px** on every tick after
     it settles (rules 8 and 19: unchanged writes and z-order changes
     repaint);
   - the crowded scenario must never flush the full 800×480 after the first
     frame (rule 20);
   - an ordinary update of the typical scenario stays under a stated pixel
     budget.

   These would have caught the "wiggle" and the 52%-of-screen repaint
   without a panel.

The harness ground is synthetic, so **no map judgement is ever made from a
baseline**. That stays with `tintpreview.py` and the panel.

### 4.8 Fuzzing

Use libFuzzer on the host build with ASan + UBSan, one target per parser of
untrusted input:

| Target | Input source | Trust |
|---|---|---|
| Feeder `aircraft.json` (both dialects) through the real filter and `parsePlane` | LAN feeder (plain HTTP), the cloud fallback (adsb.lol) | Untrusted |
| adsbdb route JSON, Open-Meteo JSON, open-notify JSON | Internet; ISS is plain HTTP | Untrusted |
| `mqttParseUri` | Console form, `/api/config` | User |
| `/api/config` POST body through `apiCfgValidate` | LAN client | Untrusted |
| Form validators: `numericArg`, hex, range, Host and Origin pair | LAN client | Untrusted |
| `buildAltUrl`, `urlAuthority`, callsign sanitising, logo key | Settings and wire data | Mixed |
| JPEG base-map tiles through `tileDecodeJpeg` (jpeg_check + the vendored TJpgDec), then the bare decoder with no validator. **Exists, by hand:** `make -C tests/host fuzz-tile` (below). The oracle, `tileJpegFuzzOne` in `tests/host/test_tile_fuzz.cpp`, is also the libFuzzer entry under `-DAR_LIBFUZZER`, and runs in the unit suite as a seeded 6,000-mutant loop | Esri over TLS with no certificate validation | Untrusted |
| HTTP/1.1 chunked transfer coding through `logic/http_body`'s decoder (rule 41). **Exists, by hand:** `make -C tests/host fuzz-chunked` (`fuzz_chunked.cpp`, the same kind of driver as `fuzz_tile.cpp`). The oracle, `chunkFuzzOne` in `tests/host/test_http_body_fuzz.cpp`, compares every input with a whole-line reference decoder (completion, every data byte, nothing consumed past the end, any split the same as none) and runs in the unit suite as a seeded 40,000-mutant loop. Measured: 60 s from the 5 seeds is ~14.3 M executions, 237 of 490 edges, 0 findings (seed 1) | The cloud fallback (adsb.lol over TLS) | Untrusted |
| PNG decode of logos (LovyanGFX's decoder, if it builds on the host) | Logo host over TLS | Untrusted (later phase) |

Run settings:

- **PR:** each target runs 60 s from the committed corpus, with a fixed seed
  so the run can be reproduced.
- **Nightly:** 30 minutes per target. New crashes open an issue with the
  minimised input.

**The tile fuzzer, today.** Apple clang ships no libFuzzer runtime, so
`tests/host/fuzz_tile.cpp` is a small coverage-guided driver of our own on
SanitizerCoverage's `trace-pc-guard`, adopted from the v7.3.0 security
review's scratch fuzzer. It calls the same `LLVMFuzzerTestOneInput` libFuzzer
would, under ASan + UBSan, and mixes mutation of the corpus (header-aware:
scan bytes, length fields, table bytes, header/scan splicing) with a
generator of random valid prefix codes, quantisers, sampling and restarts.

```sh
make -C tests/host fuzz-tile                  # 60 s, seed 1
make -C tests/host fuzz-tile FUZZ_SECS=1800 FUZZ_SEED=7
make -C tests/host fuzz-tile-redzone-check    # the redzones are live
```

- **Intra-pool redzones.** The decoder's pool is one heap block, so plain
  ASan cannot see one table overrunning into the next. The fuzz build
  defines `AR_JD_REDZONES` (a test hook in `ar_tjpgd.c`'s `alloc_pool`,
  never in the firmware or the unit suite): every allocation is followed by
  4 B of slack and 60 B of poisoned memory, the work buffer excepted (its
  spill into the MCU buffer is by design). The slack exists for one reviewed
  read, `huffext`'s `pb[16]`; `fuzz-tile-redzone-check` removes it and must
  see ASan report exactly that read, which proves the hook is live. A clean
  fuzz run without that check proves nothing about the pool.
- **Corpus.** `FUZZ_CORPUS` (default `tests/host/build/fuzz/corpus`, never
  committed) is seeded with 22 synthetic files from `jpeg_builder.h` (every
  sampling, with and without restarts and texture, grey, the patch 1
  overflow, the patch 8 extreme coefficients), and collects every input that
  reaches a new edge, one file each, the layout libFuzzer reads. No real
  tile is committed: they are Esri's content, and a tile near a home locates
  it. Real tiles of public places can be dropped into the directory by hand.
- **Measured:** 60 s from the seeds is ~106,000 executions, 316 of 740 edges,
  0 findings (seed 1). The security review ran ~5.8 M executions of the same
  driver, also 0 on the validated path.

**Corpus inputs are synthetic.** A real `aircraft.json` from the owner's
feeder is a map of the sky around the owner's home: positions cluster on the
receiver. It is personal data, and it never enters the repo. Write seeds by
hand, or generate them around the demo location in `desktop/demo_home.h`.

### 4.9 Web flasher

The flasher is a public page on GitHub Pages with Web Serial access to the
visitor's board. That makes it the project's most exposed artefact. Pages
serves the installer, the licence texts and a small root page, not the whole
repo: a root `_config.yml` excludes the rest (`pages-scope`, §4.11). The
`flasher/` URL is the same as before.

**Supply chain first.**

1. **Vendor ESP Web Tools.** Pin an exact version at least 14 days old,
   verify the npm integrity hash, copy the built bundle into
   `flasher/vendor/`, add its Apache-2.0 licence to `LICENSES/` and
   `THIRD-PARTY-NOTICES.md`, and let Renovate propose updates. SRI on the
   unpkg URL isn't enough: `install-button.js` loads further chunks by
   dynamic `import()`, and SRI covers only the entry script.
2. **CSP in a `<meta>` tag**, since Pages cannot set headers:
   `default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline';
   img-src 'self' data:; connect-src 'self'; base-uri 'none'; form-action
   'none'`. Move the inline `<style>` to a file or hash it, and drop
   `'unsafe-inline'` if ESP Web Tools allows it. `frame-ancestors` and
   report-only mode don't work from a meta tag. That's why the Playwright
   test below listens for violations.

**Tests.** Use Playwright with a lockfile under `tests/web/`, against
`flasher/` served by a local static server:

- **Smoke:**
  - the page loads with no console errors and no failed requests;
  - after vendoring, **no request leaves the origin**;
  - `customElements.get('esp-web-install-button')` is defined;
  - the manifest fetch returns 200;
  - in Firefox and WebKit the `unsupported` slot is shown (no Web Serial
    there), which tests the fallback text users actually see.
- **CSP:** zero `securitypolicyviolation` events.
- **Accessibility:** an axe scan (WCAG 2.2 A/AA) at desktop width and at 390,
  360 and 320 px, with no horizontal scroll at those widths. The button is
  reachable by keyboard and its focus is visible. The page has one dark
  theme, so axe runs on that theme.
- **Optional:** an OWASP ZAP passive baseline against the served page. It's
  cheap, and it checks the CSP for mistakes.

**Manifest and image test.** A small script, also run in the release
workflow, checks:

- `manifest.json` parses, `chipFamily` is `ESP32-S3`, the single part is at
  offset 0, every `path` exists, and `new_install_prompt_erase` is `true`
  (the merged image wipes NVS, so the prompt must stay);
- the version agrees in four places: `AR_VERSION` in `config.h`,
  `manifest.json`, the `index.html` footer and the release-notes box, and
  the tag;
- the merged image:
  - byte 0 is `0xE9`;
  - **byte 2 is `0x02` (DIO)** (rule 28);
  - the partition table at `0x8000` matches `app3M_fat9M_16MB`;
  - `boot_app0` is at `0xe000`;
  - the app at `0x10000` is **byte-identical** to `airradar-ota.bin`;
  - in CI, every component is byte-identical to the build output;
- `airradar-ota.bin` contains the `AR_VERSION` string;
- once releases are CI-built, both `.bin` files match the release's
  `SHA256SUMS` (§5).

### 4.10 Secret scan

- Run **gitleaks** once over the full history (498 commits on `main` at the
  v7.3.0 tag, after the history rewrite). Each hit is either rotated and
  recorded, or allowlisted with a reason.
- After that, run it on every push and PR.
- Custom rules, on top of the defaults:
  - `mqtt://user:pass@` with a non-placeholder password;
  - `Authorization: Basic` values;
  - `ssid`/`pass`/`ppass` string literals that aren't empty.

### 4.11 Repo-policy tests

`tools/policy-check.sh` (since v7.3.0; run it before every commit, and in CI
with `--require-private`) fails on any of the following. It prints file:line,
never the matched text. `--help` lists the checks it implements today; the
items below that it does not yet cover are still to do.

- **Private and personal identifiers:**
  - private IPv4 ranges anywhere in tracked text (documentation ranges
    192.0.2.0/24, 198.51.100.0/24 and 203.0.113.0/24 are allowed);
  - MAC addresses;
  - absolute host paths (`/Users/`, `/home/`, `C:\Users\` followed by a
    name), in tracked text and in `strings` of `flasher/*.bin`;
  - coordinate pairs with three or more decimals outside an allowlist (the
    demo location in `desktop/demo_home.h` is fine);
  - real hostnames other than the public services the firmware talks to.
- **A private identifier list kept outside the repo.** The owner's real
  location, network names, hostnames and addresses are supplied to CI as a
  secret, and as a local file outside the working tree for local runs
  (`$AR_PRIVATE_IDENTIFIERS`, default `~/.config/airradar/private-identifiers.txt`,
  mode 0600). That's what lets the check exist without itself publishing what
  it looks for. Hits are reported by entry number. Under `--require-private`
  a missing, unreadable, empty or comment-only list fails the run, and
  `AR_PRIVATE_IDENTIFIERS_COUNT` can pin how many entries it must have: in CI
  an unset secret writes an empty file, which must not read as clean.
- **Commit messages too.** `tools/policy-check.sh --commits BASE..HEAD` runs
  the private-address, host-path and identifier rules over the messages of
  the commits in the range instead of the tree, and reports the abbreviated
  commit id and the rule. Run it over a branch before it is merged.
- **The map cache's reject path writes nothing (`map-reject`).** R2-C1's
  "an upgrade boot writes nothing to flash" lives in `net/maptiles.cpp`,
  which calls FFat directly and which no host test compiles. The gate reads
  the REJECT branch of `cacheLoad()`, `cacheHas()` and `cacheClassify()`
  brace to brace, with comments stripped, and fails on a remove, rename,
  write open, wipe, key write, queued write or flash note in any of them. It
  also fails if one of those regions or the file is gone, so a rename cannot
  switch it off.
- **Only the map cache touches FATFS (`fatfs-owner`).** Rule 22, v7.3.0:
  logos and routes are RAM only. Neither `net/logos.cpp` nor
  `net/enrich.cpp` is compiled by a host test, so the gate trips on any of
  these anywhere in `firmware/AirRadar/` outside `net/maptiles.cpp` and
  `net/fscache.{cpp,h}`:
  - `FFat`, `LittleFS` or `SPIFFS`;
  - a raw partition or flash write or erase;
  - `esp_vfs_fat_*`, `fopen`/`freopen` or a FatFs `f_*()` call;
  - a string literal starting `/ffat`;
  - an `#include` of `FS.h`, `FFat.h`, `SD.h`, `SPIFFS.h`, `LittleFS.h` or
    the FatFs and wear-levelling headers;
  - an `fsFlash*()` or `fsCacheMount()` call.

  It scans every C and C++ extension, `.hpp`, `.inc` and `.tpp` included. A
  small lexer drops comments and the *contents* of string literals first, so
  `"http://x"` cannot hide the rest of its line. Reads count too: a
  read-only tier with no writer rots, and the next change adds the writer.

  **It is a tripwire, not a guarantee.** These get past it:
  - a name built by token pasting or a macro;
  - a call through a function pointer, or through a wrapper defined in an
    owner;
  - a raw string `R"(...)"`;
  - code under `#if 0`;
  - a path built at run time;
  - an untracked file.

  It makes the ordinary way of bringing a tier back fail loudly. Keeping it
  out is still review's job.
- **Rule 42's redirects stay in place (`core-lock`).** Fails if
  `firmware/AirRadar/build_opt.h` is missing or untracked, if it lacks either
  exact line `-Ddns_clear_cache=ar_dns_clear_cache_locked` or
  `-Dlwip_getaddrinfo=ar_lwip_getaddrinfo_counted`, or if `src/net/dns_lock.cpp`
  is missing or no longer defines both targets `extern "C"`. It catches the
  source half before any compile; the linked half is
  `tests/release/dns-clear-locked.sh`, because a stale build folder ignores a
  `build_opt.h` change (rule 42).
- **Known leaked captures stay out.** The blob ids of every capture the
  2026-11-06 leak hunt found are listed in the script, so a revert or
  cherry-pick cannot bring one back.
- **Neutral defaults stay neutral:**
  - `AR_DEFAULT_LAT`/`LON` are `0.0`;
  - `AR_DEFAULT_TZ` is `UTC0`;
  - `AR_DEFAULT_FEED` points at `adsb.local`;
  - the harness sets only the demo location, and `tintpreview.py`'s
    examples use the same pair.
- **Credentials never exist at build time.** No tracked file may define a
  Wi-Fi SSID or password, MQTT credentials or a Web & API password. If a
  bring-up convenience header is ever introduced (for example `secrets.h`),
  it must be gitignored, and the test fails if it is tracked.
- **Internal documents stay internal.** `UI_UX_REVIEW.md`, `docs/mockups/`
  and the superseded plans are never tracked (the `.gitignore` entries
  remain, and the test asserts it).
- **Images:** every tracked PNG carries only pixel chunks (no `tEXt`,
  `iTXt`, `zTXt`, `tIME`, `eXIf`) and nothing after `IEND`. What they show is
  the leak hunt's job (§7.3).
- **Docs match the build:**
  - the library and core pins in `BUILD.md`, `README.md` and
    `THIRD-PARTY-NOTICES.md` equal `ci/pins.env`;
  - the FQBN in `README.md` equals `BUILD.md`'s;
  - the font codepoint ranges in `CLAUDE.md` match the `Opts:` line of each
    `font_*.c`;
  - the verify doc matches the release workflow (§5).
- **Flasher hygiene:** no `src=` or `href=` to a third-party origin and no
  CDN name in the flasher's own files; a CSP meta tag with `default-src
  'none'` and no inline or eval'd script; the vendored bundle matches its
  `SHA256SUMS`; each `flasher/*.bin.sha256` matches its image.
- **Pages publishes only what is meant to be public (`pages-scope`, added
  after v7.3.0).** Pages builds the root of `main`, and a root `_config.yml`
  excludes everything but the installer (`flasher/`), the licence texts
  (`LICENSE`, `LICENSES/`) and a small root page. An exclude list is not an
  allowlist, so a file added at the root later would be published silently:
  the rule fails when a tracked top-level path is neither excluded nor
  allowed.
- **Share links:** dropped. The README's Amazon link is the owner's disclosed
  Associates link, kept on purpose, so a rule against it would only ever be
  allowlisted. The leak review's L8 was closed as not a finding.

### 4.12 Licences and notices

- Every component listed in `THIRD-PARTY-NOTICES.md` has its text in
  `LICENSES/`, and every file in `LICENSES/` is referenced.
- Paths in the notices exist. This would catch today's `src/ui/` vs
  `src/assets/` drift.
- Every first-party source carries an SPDX header:
  - `GPL-3.0-or-later` for first-party code;
  - `OFL-1.1` for the generated fonts;
  - `lv_conf.h` is derived from LVGL's MIT template, so it takes an MIT
    notice, not GPL.
- **Release assets include the notices** (`LICENSES/` and
  `THIRD-PARTY-NOTICES.md` as an archive). LovyanGFX's BSD-2 clause 2 requires
  the notice to travel with binary distributions. Until v7.3.0 the binaries
  travelled without it; the v7.3.0 release attaches the archive, which no
  tracked script builds yet. The flasher page links to the notices.
- If a new bundled component appears (a vendored library, a font, ESP Web
  Tools), the test fails until its licence is added.

### 4.13 Dependencies and supply chain

- **Actions are pinned to a full commit SHA**, with the tag in a comment.
  Permissions are minimal (`contents: read` by default). Workflow outputs go
  through `env:`, never inlined into `run:`.
- **A 14-day minimum age** for any new core, library, tool, action or npm
  package, plus a checksum or signature check when it is downloaded in CI.
- **Renovate** for Actions, npm (`tests/web/`, the vendored flasher bundle)
  and pip. A regex manager over `ci/pins.env` proposes core and library bumps.
  `README.md` says each pin is load-bearing, so these PRs are never
  auto-merged; each one needs the full gate set plus an HIL pass.
- **An advisory watch** (weekly scheduled job). The Arduino libraries have no
  lockfile that osv-scanner understands, so the job checks the pinned
  versions of arduino-esp32 (and the ESP-IDF/mbedTLS it ships), LVGL,
  LovyanGFX, ArduinoJson and PubSubClient against GitHub security advisories
  and OSV, and opens an issue on a match. `osv-scanner` covers the npm and pip
  lockfiles.

### 4.14 Gate summary

"Exists" means the check is written and passes at v7.3.0. It does **not**
mean it blocks anything: with no CI, every check below is still run by hand,
and the result is stated in the merge message.

| Gate | Tool | Runs on | Phase | Status at v7.3.0 |
|---|---|---|---|---|
| Lint | actionlint, shellcheck, ruff | PR, push | 1 | Not started |
| Secret scan | gitleaks | PR, push (full history once) | 1 | By hand, per work package |
| Repo policy, docs sync, version consistency | `tools/policy-check.sh --require-private`; the gate itself by `tests/tools/test_policy_check.sh` (fixture repos, synthetic identifiers, bash 3.2 and 5) | PR, push | 1 | **Exists** for identifiers, host paths, private IPs, flasher CDN/CSP/vendor/hashes, image metadata, leaked blobs, neutral defaults, internal docs, the map cache's reject path, the FATFS owners, rule 42's redirects (`core-lock`), rule 45's task owner and TLS bounds (`net-task-owner`, `net-tls-bounds`), its stream tripwire (`stdio-redirect`), and rule 46's Wi-Fi deinit tripwire (`wifi-no-deinit`). Docs sync and version consistency not yet |
| Licences and notices | `tools/policy-check.sh` (to extend) | PR, push | 1 | Not started |
| Target compile and warnings baseline | arduino-cli | PR, push | 1 | By hand; the warnings baseline is compared by eye |
| Size budgets | `xtensa-esp32s3-elf-size` | PR, push | 1 | Not started |
| Merged-image and manifest test | script | PR, push, release | 1 | **Exists** inside `tools/release-build.sh` (components byte-identical, byte 2 = DIO, NVS all `0xFF`, hashes); no manifest check |
| Release ELF checks | `tests/release/*.sh` | release | 1 | **Exists**: no `AR_DIAG` endpoint or heap-trap self-test, heap-trap hook in IRAM, rollback hook linked, DNS cache clear under the core lock (the last one inside `tools/release-build.sh`) |
| Harness build and headless smoke | make, SDL2 | PR, push | 1 | By hand (`make shots`, all 9 scenarios) |
| Unit tests (64- and 32-bit), ASan + UBSan | `tests/host` (`minitest.h`) | PR, push | 2 | **Exists**, 64-bit only: 585 + 44 tests, 0 failed |
| Coverage ≥ 80% per logic file | llvm-cov | PR, push | 2 | **Exists and fails the run** locally (`cov_floor.sh`, since rc3); not yet in CI |
| OTA signer | `tests/tools/test_ota_sign.sh` | PR, push, release | 2 | **Exists** |
| Release output guard | `tests/tools/test_release_out.sh` | PR, push, release | 2 | **Exists** |
| Visual baselines, repaint budgets | harness in a pinned container | PR, push | 3 | Not started |
| Static analysis with a baseline | cppcheck, clang-tidy | PR, push | 4 | Not started |
| Console: CSP and XSS | Playwright (`tests/web/run.sh`) | PR, push | 4 | **Exists** |
| Flasher: Playwright, axe, CSP | Playwright (`npm test`) | PR, push | 4 | **Exists** without axe |
| Fuzzing | libFuzzer; for tiles, `make fuzz-tile`, for the chunked decoder, `make fuzz-chunked` (own drivers) | PR (60 s), nightly | 5 | Tile path and chunked decoder only, by hand (§4.8) |
| Release: checksums, cosign, provenance, SBOM | release workflow | tag | 5 | SHA-256 files and the OTA signature only, from the owner's Mac |
| Advisory watch | scheduled job | weekly | 5 | Not started |

---

## 5. Releases

**Today:** built on the owner's Mac, committed to `flasher/`, attached to the
GitHub release, served by Pages from `main`. Pages serves the installer, the
licence texts and a small root page, and nothing else from the repo.

**Target:** CI builds the release, and nothing built on a laptop is
published.

1. Tag `vX.Y.Z` on a commit of `main` whose CI is green (checked by full
   SHA).
2. On a **GitHub-hosted** runner, the release workflow:
   - rebuilds with the pinned toolchain;
   - produces `airradar-ota.bin` and the merged `airradar-merged.bin`
     (with `--flash-mode keep --flash-freq keep`, rule 28);
   - runs the manifest and image test (§4.9);
   - writes `SHA256SUMS`.
3. It signs each binary and `SHA256SUMS` with **cosign keyless**
   (`cosign sign-blob --bundle <file>.sigstore.json`).
4. It attests **build provenance** (`actions/attest-build-provenance`) and an
   **SBOM** (`actions/attest-sbom`). The SBOM is generated from
   `ci/pins.env`: the core, the four libraries and the ESP-IDF version the
   core ships. Syft can't see Arduino libraries.
5. It publishes a **draft** release with the binaries, `SHA256SUMS`, the
   bundles and the notices archive. The owner reviews it and publishes it.
6. The flasher copy in `flasher/` is updated by a commit that contains
   **exactly** the release artefacts. The image test checks them against
   `SHA256SUMS`. Merging that commit is what makes the new installer live,
   so it needs the owner's OK like any release.

   An alternative worth considering: switch Pages to an Actions deployment
   that pulls the assets from the release. That takes binaries out of git
   entirely and makes "merge to main" stop meaning "publish the installer".

**A verify doc** (proposed `docs/VERIFY.md`) shows a user how to check a
download: `sha256sum -c SHA256SUMS`, `cosign verify-blob` with
`--certificate-identity` pinned to the release workflow and `--certificate-oidc-issuer
https://token.actions.githubusercontent.com`, and `gh attestation verify
<file> --repo MrRonco/AirRadar`. A policy test keeps its workflow path,
identity and file names in step with the release workflow.

### 5.1 Secure boot, flash encryption and OTA authenticity

- **Secure Boot v2 and flash encryption** are eFuse-based and one-way. On
  this stack they'd need a custom bootloader (an ESP-IDF build rather than
  the prebuilt Arduino core). A public image signed with the owner's key
  would also lock every user's board to that key. They are **not suitable
  for the published build.** They stay a documented option for an owner who
  wants their own panel hardened against physical credential readout. That
  is the real gain: NVS currently holds the Wi-Fi password, MQTT credentials
  and the Web & API password in plain form.
- **OTA authenticity is the more relevant control. Decided and shipped in
  v7.3.0**, both halves:
  1. With no Web & API password, `/update` (and every route that changes
     what the device runs or where it connects) answers 403, and the first
     password can only be set on the touchscreen.
  2. Every `/update` image must carry an RSA-PSS-SHA256 signature from the
     release key, verified by the core's `UpdaterRSAVerifier` before
     `Update.end()` (`CLAUDE.md` rule 32). Rollback works too (rule 31).

  What remains open from the original note: the key is held on the owner's
  Mac (`$AR_OTA_KEY`), not by CI, and cosign keyless signatures still can't be
  checked by the device. Self-builders flash over USB or build with their own
  key (`tools/ota-keygen.sh`); there is no "accept unsigned" setting, on
  purpose. A lost key means USB-only updates for every v7.3.0+ device.

---

## 6. Hardware-in-the-loop checklist

CI can't see the panel. Each release candidate gets this checklist on real
hardware, and the result is recorded in `docs/hil/vX.Y.Z.md`: date, board
revision, firmware SHA, who ran it, pass or fail per item, and the readings.
Readings are written **without** IP addresses, coordinates or network names,
and the leak hunt (§7.3) covers the record.

**Never install the merged image on the configured panel.** It is a
first-install image: it pads `0x9000–0xdfff` with `0xFF`, which wipes NVS,
including the Wi-Fi password, which is never served back (rule 28). First
install is tested on a **spare or deliberately erased board**.

| # | Item | Pass |
|---|---|---|
| 1 | Merged image via the web flasher, on a spare board | Boots to the first run's Wi-Fi list, captioned SETUP 1 OF 4. No watchdog loop on the serial console. |
| 2 | First run: Wi-Fi, numpad location, optional password and feeder | Connects; every close and the keyboard's close key go back one step; the main screen is unreachable until Wi-Fi and a location are set; no map is fetched or cached during the run (item 29); map arrives within ~30 s of `[firstrun] done` |
| 3 | GT911 address over 5 power cycles | Touch works every time (rule 4) |
| 4 | Display: no black screen, correct colours | PSRAM is OPI (rule 1). The colour order is right. |
| 5 | Touch targets: gear, `?`, both range chevrons, legend dismiss | Each does exactly one thing. The chevrons step in their own direction (the v7.2.6 bug). |
| 6 | OTA from the previous release to the RC on the configured panel | Settings survive. The new version shows in `/metrics`. Since v7.3.0, a few seconds after Wi-Fi is up, serial shows "image confirmed". |
| 7 | OTA with a truncated, corrupt, unsigned or wrong-key image | 500 with the reason ("image is not signed", "signature does not match the release key"); no reboot; still running the old version |
| 8 | With a Web & API password set: unauthenticated `/update` and `POST /api/config` | 401. `/api/heapwalk` is not in a release build at all. |
| 9 | A request with a foreign `Host` | 403 (rule 15) |
| 10 | 30-minute watch, plus `/api/stalls` | No whole-screen shake. No long stalls with zero flushed pixels beyond the previous release's rate (rule 23). |
| 11 | Heap soak (2 h minimum; **24 h** if the change touches tasks, TLS, JSON documents or flash writes) | `heap_min` and `heap_largest` stay above `AR_TLS_HEAP_FLOOR`/`AR_TLS_BLOCK_FLOOR`; no unexpected shed fetches; no reboot |
| 12 | Map cache across a reboot, and after an `AR_MAP_RECIPE` bump | Cached map reused; recipe change refetches each range in place, no wipe (rule 24) |
| 13 | MQTT to Home Assistant | Discovery entities appear; the emergency binary sensor exists |
| 14 | Night mode | Blanks in the window; a tap wakes it for 30 s |
| 15 | Feeder failover | Local, then the alternate path, then CLOUD, shown correctly. A feeder that answers 200 with a body it cannot parse does **not** go to CLOUD; `airradar_feed_parse_failures` rises and the Overview reads `FEED · <reason>` instead. A 200 that is not a feed at all (`NO ARRAY`) tries the alternate path first, still never CLOUD. **Cloud takeover and backoff (rule 41; FAILED on v7.3.0 before it: adsb.lol 426s HTTP/1.0, and the panel stayed local with 0 aircraft and a TLS attempt every 2 s).** Needs the USB serial console. (a) Point the feeder URL at a closed port on the feeder host: the Overview reads `CLOUD · Ns` **within 15 s** (one 2 s poll plus the cloud fetch; up to 30 s if serial shows `TLS held - cloud pass deferred`, the map mid-mosaic). Serial shows `fetch(cloud): N in range` and never `cloud -> HTTP 426`. (b) Restore the feeder URL: local again within **10 s** (the poll runs every 8 s while CLOUD is the source). (c) Block `api.adsb.lol` at the router (DNS or firewall), then close the feeder port again and leave it 70 min. The source stays local, so the poll stays at 2 s, which is v7.3.0's worst case. Serial prints `[feeder] cloud failed: <reason> (HTTP n)` and then `[feeder] cloud failed (n in a row) - next attempt in W s` per attempt. At the local cadence W reads **8, 16, 32, 64, 128, 256, then 300** for good (rounded up to the second; the wait runs from the attempt's end). Count the `cloud failed:` lines: **at most 7 in the first 10 min** and **at most 12 in each hour after** (v7.3.0: one per 2 s poll, ~300 in 10 min). `airradar_cloud_failures_total` must equal that count, `airradar_cloud_last_failure` reads `transport` while the cloud is blocked, and `airradar_feed_parse_failures` does not move. `/api/stalls` and `airradar_heap_largest` should be no worse than on the local feeder; the local attempts cost no TLS. (d) Reopen the feeder: local within **4 s** of the next poll, whatever the backoff says. If serial shows a cloud attempt in flight when you reopen it, allow that attempt's bound as well. That is at most 62 s plus DNS: the TLS essential wait (`AR_TLS_ESSENTIAL_WAIT_MS`, 12 s, only when the map holds the slot), the TCP connect (5 s), the handshake (`AR_CLOUD_HANDSHAKE_S`, 10 s), the request and headers (`AR_CLOUD_HEAD_MS`, 20 s, timed from the connection), and the body (`AR_FEED_CLOUD_BODY_MS`, 15 s). With the cloud blocked, it is a few seconds. (e1) After (d), close the feeder again with the cloud unblocked: **CLOUD within 15 s**. The answers in (d) reset the backoff, so this fails if the reset is broken: you would wait up to the 5 min cap. (e2) Without (d), at the cap (W read 300) with the feeder still closed, unblock the cloud: CLOUD within **5 min**, and not before the W printed for the last failure. (f) Kick: at the cap with the cloud blocked, change the range by one step. The next attempt follows within **10 s** and prints W = **8**: a user action resets the exponent. Change the range again at once: no attempt comes until 8 s after the last failure ended (the floor). Record the counts and W values only, never the feeder's or the router's address. |
| 16 | No password set: `POST` to `/forget`, `/wifi`, `/net`, `/integrations`, `/update`, and `ppass` in `/api/config` | 403 each, no reboot, settings intact. The panel shows WEB CONSOLE OPEN; setting a password on the panel removes it without a reboot. |
| 17 | Rollback: a signed test image that resets in `setup()` after the display comes up | Boots the previous image within 2 resets |
| 18 | Six different wrong passwords from one address | 401 ×6 (the first five are free, `AR_AUTH_FREE_FAILS`; the sixth starts the lockout), then 429 with `Retry-After: 30` on the next request, even with the right password. Six identical wrong passwords never lock (R2-S7: a repeat is not a new guess); the panel's own settings stay usable |
| 19 | Four slow connections at once, in two shapes: (a) each sends a partial head in **one** write (the request line and one header byte) and then **stalls**; (b) each **keeps dripping** one byte a second from the first byte | In both, `/api/stalls` web stage stays under 100 ms. (a) Each gets **408 at about 2 s** (`AR_WEB_REQ_DEADLINE_MS`; host test `partial_head_waits_then_times_out`). (b) Each is refused **at about 1 s**, when its second byte arrives as a second segment: **414** while still in the request line, **431** once in the headers (a client that sends the line in one write and then drips header bytes gets 431). lwIP peeks only the first segment, so a drip can never complete a head (`nonempty_truncated_peek_is_still_refused`, `head_split_across_segments_is_refused_not_waited_on`). A 408 for shape (b) means the gate waited on a split head: a regression. |
| 20 | Map from Esri World Dark Gray Base | `airradar_map_status{reason="ok"}` within one fetch; the credit under the disc is ONE line, "Esri · (c) OpenStreetMap", centred between the cards and legible at 0.9 m (on `/screen.bmp` its box is **304,459-495,471** and its brightest ink at least 3:1 against the ground beside it; do not publish that capture); Settings › System › About shows the whole credit, "Esri, HERE, Garmin, (c) OpenStreetMap contributors, and the GIS user community", on two lines with nothing cut off, and "OpenStreetMap data: ODbL" beneath; one `/mp/r*` write per range. On a panel upgraded from a build that cached a map, no map and no credit are drawn until the first Esri fetch lands, and no flash write happens before that fetch's own cache write |
| 21 | Tile decode cost on core 0 (security review S-S6, code review HIL 3) | Serial `[map] decode N ms in all, worst tile W ms, stack free S B` after each 15-tile fetch: **N at most 1,500**, **W at most 1,000**, **S at least 2,048**; no task-watchdog line and no reboot during the fetch; `airradar_heap_largest` never below 20 KB around it. Record N, W and S. |
| 22 | adsb.lol's ODbL credit (cloud fallback) | Point the feeder URL at a closed port on the feeder host until the Overview reads `CLOUD · Ns`, which takes **at most 15 s** (item 15; on v7.3.0 before rule 41 it never came, so this item could not be run). "ADS-B: adsb.lol, ODbL" appears above the Overview card together with that status line (both follow the same apply), legible at 0.9 m, glyphs intact, clear of the card and, with no password, of the WEB CONSOLE OPEN banner. On `/screen.bmp` its box is **12,7-179,19** and no other element has moved; do not publish that capture. Over a 5-minute hold on the cloud, `/api/stalls` records no more stalls than the same hold on the local feeder, and no whole-screen shake (the per-tick repaint itself, 0 px while the source holds, is `desktop --check cloudcredit`'s job; a 168 x 13 repaint is far below what a stall records). The console footer adds "Aircraft: Contains information from adsb.lol, which is made available under the Open Database License (ODbL) 1.0", both links working, within one 10 s console poll and without a reload. Restore the feeder: the credit goes when the status line next reads the local source, the footer's notice within one 10 s console poll, and it is absent on a fresh load. |
| 23 | Settings tabs (Option B) | Each of RADAR, DISPLAY, NETWORK and SYSTEM opens its own two cards at the first tap. A tap anywhere on a 128 x 52 tab (24.4 x 9.9 mm) selects that tab and no other, including near the border between two tabs, and no tap there opens a row. The selected tab is ivory with a cyan bar under it; the others are dim with no bar. Nothing on any page scrolls, and no value or key is cut. On `/screen.bmp`, the tabs start at x **184/312/440/568**, y **22**, the cards at x **24** and **412** from y **84**, and nothing is drawn below y 463; do not publish that capture. A tab switch is one repaint of at most **312,384 px** with bbox **19,19-780,468** (the harness measures 307,120-308,506 px; lvgl adds 5 px on every side). If `/api/stalls` records the switch, it shows those numbers and is not a zero-pixel stall. Re-tapping the open tab records nothing. Ten quick switches cause no whole-screen shake. WEB ACCESS Address reads `http://` plus the IP that serial prints when the web server starts (do not record the IP). ABOUT Version matches `/metrics`. Close and reopen: the same tab. Open the feeder editor and close it: back on NETWORK. Reboot: RADAR. With no password, the banner reads WEB CONSOLE OPEN · SETTINGS › NETWORK with both separators drawn, not boxes. The Web password row still refuses a short password in its editor and clears the field. |
| 24 | OTA notice during a signed upload (item 6) | Watch the panel for the whole upload. Before the image starts to flow the screen turns black around the UPDATING FIRMWARE card, in one repaint. **Record** the serial line `[ui] update notice drawn in N ms` (render plus flush of the whole screen, paid before the first byte is read; it counts against the 5 s idle budget, so anything near 1,000 ms is worth a note). For the rest of the upload, outside the card the screen stays black: **no visible sliding or wrapped copies of the dashboard** (side cards, clock, map). The card may jitter; the scanline bands, if any, are dark. A refused upload (item 7) brings the dashboard back on the next tick with nothing left of the black field. `desktop --check otanotice` is the pixel contract (384,000 px flushed once, every pixel outside the card black); the panel is the only place the DMA misfetch shows. |
| 25 | Request gate peek/FIONREAD race (a short GET refused 414) | Run `tools/race414.py HOST --tries 2000`; it prompts for the Web & API password (with none set, press Enter), so the password never goes in argv. (`HOST admin:PASS` also works but is discouraged: shell history and the process list see it.) It repeats: connect, wait a random 0-4 ms, send one normal ~150-byte `GET /api/state` with Basic auth as `admin` in a single write, read the status line, close. Pass: **0 x 414**, and nothing but 200, in **2000** tries. Before the fix it gave 1 x 414 in 400, so about 5 are expected in 2000; sequential curl never shows it. Then, so the fix has loosened nothing: a request line over 1,024 bytes gets 414 and a head over 1,436 gets 431, both at once, and item 19 passes in both shapes. Do not record the address the script was pointed at. |
| 26 | No whole-disc repaint on a new aircraft or an ISS pass (rule 19; the random 188,356 px refresh) | **Before the fix**, on the previous build, record the readings from a **fresh boot**: sample `/api/stalls` and `/metrics` (`airradar_in_range`, `airradar_heap_min`, `airradar_psram_free`, `airradar_uptime_seconds`) for 60 min of normal traffic, with no range or unit change in the window. Expect at least one ST_LVGL entry of **188,356 px, bbox 183,23-616,456, n=8**, each within about 1 s of `in_range` reaching a new high since boot or of an ISS appearance. **Pass, after the fix:** over the same 60 min from a fresh boot, `/api/stalls` holds **no entry with the exact pair 188,356 px and bbox 183,23-616,456**, including at an ISS appearance if a pass falls in the window. That pair is the failure signature; the px count alone or the bbox alone is not. **Record any near miss** (another large refresh over the disc area, whatever its px or bbox) with its time, px, bbox, `n` and the `in_range` value at that moment, and do not count it as a failure of this item: it may have a different cause, such as a map generation arriving. Instrument it before deciding (rule 21). `heap_min` is not lower than before by more than the measured blip cost. That cost is **0 B of internal heap**: LVGL allocates through `ps_malloc` (`lv_conf.h`), so the 40 holders cost about **45 KB of PSRAM** (about 1,136 B each with heap overhead), all paid in `setup()`. Expect `heap_min` unchanged within its usual spread, and `airradar_psram_free` a few minutes after boot lower by no more than about 45 KB. By eye: the range numerals still draw above a blip sitting on one (B10 not regressed), and blips draw above the N/E/S/W letters. `desktop --check discraise` is the invalidation and z-order contract; only the panel shows the flush. Do not record the address or a capture of the map. |
| 27 | No logo or route flash write (rule 22, v7.3.0 option B) | Needs a Web & API password (without one `/api/stalls` hides the event list, though the per-stage counts stay) and, for the last check, the USB serial console. Run it inside item 11's 24 h soak, from a fresh boot, with no range or location change during it. Baseline, written before the change: the RC3 21 h soak logged **16 `logos` and 9 `rtcache`** zero-pixel stalls. **Pass:** "per stage" has **no `rtcache` row** (the stage is gone), and **no `logos` stall of 150 ms or more** with 0 px. The only `[map] cache rN written` serial lines come in the first minutes after boot (a range missing from the cache) or right after a user change. Serial shows no `[logo] cached` line and no `cached routes loaded` line. After a reboot, logos come back one per 6 s pass and routes one per 9 s as aircraft appear. Record every other zero-pixel stall of 150 ms or more with its stage, its `t=` and `airradar_wifi_reconnects` at the time: on every auto-reconnect the core's `STAClass::connect()` hands the station config back to `esp_wifi_set_config()` with `WiFi.persistent` on, which goes through NVS, and this is the reading that says whether that is a flash write that shakes. |
| 28 | No reboot on a Wi-Fi rejoin while a hostname lookup is in flight (rule 42; **FAILED on RC5**: the first rejoin of the first run printed `assert failed: udp_remove ... udp.c:1199 (Required to lock TCPIP core functionality!)`, then `Rebooting...` and `rst:0xc RTC_SW_CPU_RST`) | Needs the USB serial console and the image passing `tests/release/dns-clear-locked.sh`. The crash needs a cache clear (the first hostname lookup after the IP state changed) while another task's lookup is still waiting, so this item counts that condition rather than assuming it: serial prints `[dns] cache cleared under the core lock (#n, k lookup(s) in flight)` for every clear, `/metrics` counts them in `airradar_dns_cache_clears_total` and those with k > 0 in `airradar_dns_cache_clears_pending_total` (an indicator, not a bound: a counted lookup may already be past its DNS stage, and lookups outside the Network library, such as SNTP and MQTT, are not counted). Leave the feeder URL at the default (`adsb.local`, which unicast DNS never answers, so its lookup waits out lwIP's retries); map, weather and ISS on. **(A) Mandatory, the RC5 path, on an erased spare board** (never a configured one, rule 28): install the merged image, and in the first run pick a wrong network (or the right one with a wrong password), let it fail, then join the right one. (A) is a **reproduction attempt**, not the gate: the precondition may or may not occur in one first run. Record the largest k on the `[dns]` lines and `pending_total` at the end. **Pass:** no `assert failed`, no `Rebooting...`, no `rst:` line; at least one `[dns]` line; `airradar_dns_cache_clears_total` at least 1 and `airradar_dns_redirect_missing` 0 once weather shows (0 clears there, or the serial `[dns] WARNING`, means a stale build: stop). **(B) Rejoins:** note `airradar_uptime_seconds`, `airradar_wifi_reconnects` (R0), `airradar_dns_cache_clears_total` (C0) and `..._pending_total` (P0). Cut the access point's 2.4 GHz radio for **10-15 s** (short, so the tasks that were resolving when it dropped are still waiting when it returns), restore it, wait for `[net] reconnected (#n)` plus 30 s, and repeat. (B) is **the gate**. It needs control of the access point: nothing on the panel drops a working link (`logic/wifi_flow` keeps a connected station through the Wi-Fi screen by design), so without router access run (B) on the spare board from (A), joined to a phone hotspot, and switch the hotspot off and on. That has three costs. The hotspot's name and password stay in the spare board's NVS, so erase the board afterwards. Map tiles, weather and the rest are fetched over the phone's cellular data for the whole run. And a phone's resolver may answer `adsb.local` at once with NXDOMAIN, so lookups may rarely be in flight at a rejoin: if `pending_total` does not rise by 5, the run is inconclusive, as below, not a pass. Never re-enter and save the password to force a rejoin: that is an NVS write each time. What a rejoin itself writes is not proven: the core's auto-reconnect hands the stored station config to `esp_wifi_set_config()` with `WiFi.persistent` at its default (on), and IDF's NVS is expected to skip an identical blob, which nobody has measured here; record any zero-pixel stall of 150 ms or more at a reconnect, as item 27 does. Stop after at least **10 rejoins and P ≥ P0 + 5**, or give up at 40 rejoins. **Pass:** across all of them, serial shows no `assert failed`, no `Rebooting...` and no `rst:` line; `airradar_uptime_seconds` only ever grows; `airradar_wifi_reconnects` is **at least R0 + the number of rejoins** (a cut can cost more than one reconnect); `pending_total` rose by **at least 5**; the Overview status line keeps updating after each rejoin. Fewer than 5 pending clears after 40 rejoins is **INCONCLUSIVE, not a pass**: the precondition was never met, so the run could not have failed. **(C) Control, if a spare board is free:** the same (B) on RC5 (it has no `[dns]` lines or counters, so count rejoins only). RC5 is expected to reboot; if it survives 40 rejoins, (B) is too weak to prove the fix and must be redesigned before it counts. Record the number of rejoins, R0/C0/P0 and the final counts, and the largest k seen, never a network name or an address. |
| 29 | No map fetch or cache write during the first run (owner decision after RC5) | A spare or erased board only (rule 28), with the USB serial console. Baseline, written before the fix: RC5 (cb925ad) logged **8** `[map] cache rN written` lines and **1** `[map] cache wiped (location changed)` between `[firstrun] step 1 -> 2` and `[firstrun] done`, the first four for lat 0 / lon 0, and `/api/stalls` showed **72** `map` stalls, max 232 ms; the owner could not type. **(a) Erased board**, merged image (item 1), the whole first run (Wi-Fi, numpad location, password and feeder) typed at an ordinary pace. **Pass:** serial shows `[map] first run - cache and fetch wait for setup` once at boot (on every first-run boot, whether or not the cache partition mounts), and between the first boot and `[firstrun] done` **zero** `[map] fetch`, **zero** `[map] cache rN written` and **zero** `[map] cache wiped` lines; the `map` stage of `/api/stalls` has **no** entries; no shake while typing on any step. After `done`: `[map] fetch` for the saved location (not 0,0) **within 5 s**, unless the TLS gate is shut at that moment, in which case the fetch is the next `[map]` retry (`AR_MAP_RETRY_MS`, 30 s; note `airradar_heap_min` and `airradar_heap_largest` if so); the map on screen **within ~30 s** of that fetch; then the other ranges prefetched and written as on any boot without a cache (a short shake on the main screen is accepted). One `[map] cache wiped (no usable key)` right after `done` is expected here: the erased partition has no key, so the first pass writes one (no files to remove). Then cut power on the location step of a second run: the next boot resumes at the location step with the same zero counts, and the map follows `done` the same way. **(b) A board that still holds RC5's lat 0 / lon 0 cache** (the only layer that exercises the real wipe-then-load order of the deferred open): RC5 is not a published image, so build it: check out cb925ad (the `release/v7.3.0` commit RC5 was built from) in a scratch worktree, erase the spare board fully (`esptool --chip esp32s3 erase-flash`), then `arduino-cli upload` that build with the `firmware/BUILD.md` §3 command line. Join Wi-Fi and stay on the location step until RC5 has written **all four** `[map] cache rN written` lines for 0,0 (the shown range first, then the three prefetched ranges, roughly 20 s apart). Cut power only in the quiet gap after the last one, with no `[map] fetch` or `prefetching` in progress: a cut mid-write can damage the FAT, rule 38 then refuses to format, the cache stays off and the deferred open this run exists to test never runs. Then upload this build the same way, with the BUILD.md command line and **never** an erase-all-flash option (the Arduino IDE's "Erase All Flash Before Sketch Upload"): that upload writes the app, not NVS or the cache partition. If the next boot prints `[fs] cache mount failed`, the run is **void**, not a fail: erase the `ffat` region as in BUILD.md §E and start (b) again. The boot resumes at the location step. **Pass:** the same zero counts until `done`, and no map is drawn on any first-run screen. On the first pass after `done`, exactly one `[map] cache wiped (location changed)`: up to four file removes plus the key write, a one-time stall of up to about **1 s** on the main screen (rule 22, ~150-220 ms per flash operation), accepted, recorded under the `map` stage of `/api/stalls`; then the fetch for the saved location as in (a), and no `[map] cache hit` for any file of 0,0. Record the counts, the stall and the times only, never the location. |
| 30 | The panel rejoins its stored network unaided after an access-point restart or a power cut (rule 43; **FAILED on RC6** c53e916: across several router restarts, `[net] reconnected (#3)` was followed 7 s later by `[dns] cache cleared under the core lock (#4, ...)`, the address gone again, and then nothing: the router was back within 1-2 min, the clock and navigation stayed live, and the panel stayed offline for 4.5 min until the stored network was re-selected by hand in Settings › Network › Wi-Fi; RC6 does not print why the station dropped) | Configured panel with its stored network, a Web & API password (without one `/api/stalls` hides its event list), the USB serial console, and control of the access point (AP). Never touch the panel during a run. Before the first run note `airradar_uptime_seconds`, `airradar_wifi_disconnects_total` (D0), `airradar_wifi_rejoin_attempts_total` (A0) and `airradar_wifi_reconnects` (R0). **(a) Five AP restarts:** restart the AP fully (power or its reboot command, not just the radio) and wait for it to serve again. Mark **T**, the moment another device (a phone) can join it. Then wait for the panel. **(b) Power cut, once:** AP off; power the panel off and on; serial prints `[net] stored WiFi failed - rejoining in the background`; bring the AP up **at least 2 min** later and mark T the same way. **Pass, every time:** (1) serial prints `[net] disconnected (reason N NAME)` for every station drop and failed attempt; **record each N and NAME**: they are the measurement that names the cause the RC6 build could not print, and the reason a core reconnect stops is expected among them (rule 43); (2) `[net] reconnected (#n)` within **240 s of T** (`AR_WIFI_REJOIN_CAP_MS`, 180 s, plus 60 s for the association, DHCP and the AP's own settling), with nobody touching the panel, followed by `[net] link back after S s offline (k app rejoin attempt(s))`: record k (0 means the core reconnected by itself and this run did not exercise the rejoin; k at least 1 means the rejoin did it); (3) the `[net] rejoin attempt #n after S s offline via P - next in W s` lines come **30 s** after the drop (or after the boot's 15 s connect gives up, in (b)) and then W reads **60, 120, then 180** for good (each attempt within 1 s of the W printed before it); (4) no reboot: `airradar_uptime_seconds` only grows, and serial shows no `rst:` line and no `Rebooting...`; (5) after each rejoin the Overview status line updates within one feeder poll and `/metrics` answers; after (b) also the web console, with `[web] up at` on serial, which a boot without Wi-Fi never printed before (and NTP: the clock is right within a minute); (6) `airradar_wifi_disconnects_total` rose by at least the number of `[net] disconnected` lines, `airradar_wifi_rejoin_attempts_total` by the number of `rejoin attempt` lines, and `airradar_wifi_last_disconnect_reason` is the last N printed. **(c) Stays out of the Wi-Fi screen's way, once:** during an outage open Settings › Network › Wi-Fi and stay on the list for 90 s: no `rejoin attempt` line while it is open (the screen has stopped the station to scan). Leave it with the close button: the screen resumes the stored network itself, and the next `rejoin attempt` line, if the AP is still down, comes no sooner than 30 s later. Repeat with the password editor open on a picked network: no attempt while it is up. **(d) Associated with no address (optional, only if the router can hold its DHCP server off while the AP is up):** start the AP with DHCP off, wait for the panel to associate (serial shows no `[net] reconnected`), keep DHCP off for **10 min**, then turn it on. Pass: one `rejoin attempt #n after S s offline via reassociate - next 180 s after it reassociates` line **180 s** (`AR_WIFI_REJOIN_ASSOC_CEIL_MS`) after **each** association, never `via begin` while associated, and `[net] reconnected` within 240 s of DHCP coming on. The schedule is flat, not the backoff: `WiFi.reconnect()` disconnects first (normally shown as `[net] disconnected (reason 8 ASSOC_LEAVE)`), so every reassociate ends its association and the next association starts its own 180 s ceiling; the logic ends it at the reassociate itself, not when a loop pass happens to see the drop (round 4) (round 3; the round-2 text quoted 180, then 60, 120, 180 s, which the device cannot produce). The association itself is not printed, so the computable pass value is the spacing: **at least three** `via reassociate` lines in the 10 min, each **180-190 s** after the one before (the ceiling plus the few seconds re-associating takes; record each gap). A gap of 60 or 120 s fails it: that is the unassociated backoff applied to an association. (7) **No flash write from the rejoin (round 2, rule 22):** every `rejoin attempt` line reads `via connect` or `via reassociate` (`esp_wifi_connect()` with the config the core already holds; no `esp_wifi_set_config()`, so no NVS write by construction), and `/api/stalls`, read after each run, holds **no zero-pixel stall of 150 ms or more** whose `t=` falls within 2 s after any `rejoin attempt` line (match the serial uptime against `t=`). A `via begin` line means the core's config was not the stored network: expected never in this item, so record it, and the run passes only if (7)'s stall rule still holds for it. Stalls of that kind at the core's own reconnects (k = 0 runs) are item 27's question and are recorded, not failed. **A stall in that window that another flash writer explains does not count** (round 3): a map-cache write, shown on serial as `[map] cache r<km> written`, `write failed` or `cache wiped` at the same uptime, or the stall's stage is `map` (round 4: the busy column's `M` is never set, so it cannot be the sign). Record it with its writer and keep reading; a run passes only if every stall in a 2 s window has such an explanation or is absent. (The route-cache flush and the logo save that used to be the other writers went with v7.3.0, `enrich.cpp` and `logos.cpp`: RAM only, so they cannot be the explanation.) **RC6 fails it:** (2) at the 21:14:39 drop (and the round-1 build would fail (d): it held for as long as the station stayed associated) (no unaided rejoin after 4.5 min), and (1) and (3) outright (no such lines). Record per run: T to `reconnected` in seconds, k, every reason N and NAME, the W sequence; never a network name, a password or an address. |
| 32 | The internal-heap trap names what held the RAM (rule 44; **unexplained on RC7** 8018d5a: `airradar_heap_min` fell to **744 B**, then 560 B, then 524 B, about every 6-12 h, each time beside a route TLS fetch, once with free at 88,896 against a baseline of about 152 K; nothing on the device could say which tasks, which TLS phase or which allocation held the RAM) | Configured panel with the USB serial console and a Web & API password. Nothing in this item is personal: the trap prints sizes, task names, fixed route paths and code addresses (resolve them with addr2line against the shipped ELF), never heap bytes, a URL or a query. **(a) Self-test bench image**, built with `-DAR_HEAPTRAP_SELFTEST=1` and uploaded over USB with the `firmware/BUILD.md` command line (never the merged image, rule 28). Before the self-test runs, note the steady `airradar_heap_free` (B, about 148 K). **Pass:** (1) boot prints `[heap] trap armed: dip below 16384 B, re-arm at 20480, sampler 1 ms on core 1 prio 2, ring 8, tasks 40` and no `no PSRAM for the snapshot` line; (2) about 60 s after boot (later only while a network task or the TLS slot is busy, never later than 120 s) `[heap] selftest: start`, then exactly **one** dip episode, `#1`: `[heap] dip #1.1 at ... free F largest L min M psram P; sampler low S; capture C us, walk W us` with **F below 16,384** (record F), **C at most 5,000 us** and **W at most 3,000 us** (the task walk runs under the kernel lock: record both), then its `blocks` line, its busy/TLS line, two history lines (`free by 8 samples over N ms` and `free by 128 samples over N ms`, values falling towards F; record both spans, which are about 127 and 2,047 ms unless a tick was late), its `last start/end, ms before:` line (eight kinds, `-` for a kind not seen since boot), its `event` lines, `tasks N, listed N` (N at most 40) and N `task` lines that include `loopTask` and `heaptrap` (`p2 c1`, **hwm at least 1,024**, measured during this capture, which is the sampler's deepest stack use); captures `#1.2` and `#1.3` only if free fell another 4 KB, each with `largest n/a`, `blocks not read: a deeper capture` and `tasks not walked`, and **C at most 500 us** (they take neither walk); (3) **at least one** `[heap] alloc failed: 1048576 B caps 0x804 in loopTask at ... ms, free F2` line (the self-test's own request; F2 below 16,384) followed by ` from 0x...` caller addresses, of which addr2line resolves one to `selfTestRun`; (4) `[heap] dip #1 over after D ms, S samples: lowest W, heap_min M`, followed by its two `[heap] dip #1 over free by ...` history lines whose lowest value is W or within 1 KB of it (the bottom and the rise), with **D at least 100** (the hold), **S at least D / 2** and **W at least 8,192 and no higher than the `free` of the `[heap] selftest: held` line**; one `[heap] new min M ... sampler low S2` line with **S2 at most 16,384** and no `shorter than the sampler's period`; and `[heap] selftest: done` with the sampler's poll cost, **average at most 20 us** (2% of the period, now including the history and event log; record the average and the maximum); (5) `/metrics` afterwards, read before (c)'s `[heap] selftest: burst ssss (4 dips): start` (it comes 30 s after (a)'s lines have all printed): `airradar_heap_dips_total 1`, `airradar_heap_dip_low_bytes` = W, `airradar_alloc_failed_total` **equal to the number of `alloc failed` lines printed**, `airradar_heaptrap_overflow_total 0`, `airradar_heaptrap_deeper_skipped_total 0`, `airradar_heap_sampler_min_bytes` at most W, `airradar_heap_unseen_lows_total 0`; (6) `airradar_heap_free` back within **2,048 of B** within 10 s, no reboot (uptime only grows, no `rst:` or `Rebooting...`), and **no `[stall]` of 50 ms or more in `/api/stalls` that the trap's printing caused** (the self-test itself blocks loop for its 100 ms hold; nothing after `[heap] selftest: done` may). Any further `alloc failed` line (a Wi-Fi, lwIP or mbedTLS request that met the low) is recorded with its task, size, caps and callers, not failed: it is the trap working. **Console paused** (optional, recommended): repeat with the terminal attached but its output paused (XOFF, or a stopped reader) for 10 s across the self-test; loop must show no `[stall]` of 100 ms or more caused by the trap (the gate probes the console once a pass at most), the dropped lines appear in `airradar_heaptrap_overflow_total`, and output resumes when the terminal does. Step (a) does **not** exercise a deeper capture ((c)'s `D` dips do), hysteresis, the web route, the loop-stage field (loop is in `delay()`, so it reads `loop`), an ISR or cache-off record, a TLS session line or a `min #K` capture; those are proven only by the host suite and, if they occur, by (b). **(b) RC8 release image, 24 h soak**, with the same watchers as RC7 (stallwatch, heapwatch, the console logger, soakwatch). **Pass:** the RC7 soak criteria (no reboot, crash, assert or Wi-Fi drop, `tls_shed` 0, no unexplained shake, item 11) with `airradar_heaptrap_overflow_total` at **0** and no loop stall the trap caused; boot prints the armed line of (a)(1) and never a `[heap] selftest` line. The trap itself costs about 5.1 KB of internal RAM (4.8 KB on RC8), so a healthy panel's TLS lows should sit near 22 K, not RC7's 26-27 K -- an estimate, not a measurement. **At hour 1, record `airradar_tls_session_low_bytes`, `airradar_tls_low_sessions_total` and `airradar_heap_min`** before reading anything into the 20 K floor: if the hour-1 session low is already under 20 K on a healthy panel, `[heap] new min` and `[heap] tls session` lines are the new normal, not an abnormal low, and the report says so and gives the measured value. Otherwise those lines mean an abnormal low. **Also at hour 1, record the offset `airradar_heap_min` minus `airradar_heap_sampler_min_bytes`**: `heap_min` is a sum of per-region minimums reached at different times, so it sits below anything the sampler can see by a steady amount; a later gap of that size is construction, not a hidden dip. Between 10 and 15 min after boot the console prints one `[heap] baseline at T ms: free F largest L; blocks A used (B B), N free; busy ...; tls ...`, taken at the first moment with no network task and no TLS holder: **record it**; it is the steady state a dip's `blocks` line is compared with. If it ends `not idle by the give-up time`, or its busy or TLS field is not `none` / `free`, it is not a steady state: say so and do not compare against it. It is printed once, so have the console open by minute 10. Then, whichever happens: **no dip, no new-min line and no failed allocation** (`airradar_heap_dips_total` 0, `airradar_alloc_failed_total` 0, `airradar_heap_min` at or above 16,384 throughout): the low did not recur in 24 h; report it as **not reproduced, not as fixed**, and the owner decides whether that is enough. **A failed allocation** is evidence to read, not a failure: some callers probe and fall back, so a non-zero `alloc_failed_total` is not by itself a fault; record each line's size, caps, task and resolved callers. The **first** field record from a task other than `loopTask` is the only proof that the hook unwinds safely off the bench: its `from` list must resolve to plausible callers (or read `callers not read: stack low`, or `free not read: stack low`), and the panel must not reboot at that second. **A dip**: the `[heap] dip` block, read against the candidates, must state which it supports and which it rules out: a TLS handshake (the `tls` holder `held` a few hundred ms or less, a few 16-20 K blocks in use) against a body read (held for seconds); three or more 12 KB network task stacks at once (count `feeder`, `route`, `wx`, `iss`, `logo` and `mapfetch` in the task lines and `start` events with no `end`); a Wi-Fi RX or pbuf burst (many more `blocks used` at the edge capture than on the `[heap] baseline` line -- the deeper captures carry no block counts -- a fall over a few samples in `free by 8 samples`, no task started); a web response overlapping the handshake (`loop web /metrics` or `/api/stalls`, a `web` event); or an allocation nobody has measured (none of those). The `[heap] tls session` lines say whether every route session comes close or one is special. The `last start/end` line names the overlap even when the event lines have been crowded by feeder polls and web watchers: an `iss` start a few seconds before the `tls` grant, with no `iss` end after it, is the ISS-plus-route overlap. **A `[heap] new min` line with `shorter than the sampler's period`** (and `airradar_heap_unseen_lows_total` above 0) is a dip under 1 ms: its `capture min #K follows` snapshot has the task list and events. **The sampler pauses for every flash write** (rule 22, 150-220 ms), but so does every task that could allocate, so the heap can only move from an ISR meanwhile; a dip that outlasts the write is captured at the sampler's first sample after it. A history span much longer than its sample count (`over 300 ms` for 128 samples) marks such a pause. Then the owner decides whether a fix belongs in v7.3.0. **RC7 is the negative control:** it prints none of these lines and cannot say what held the RAM at 09:52:59. Record the counts, the lines' sizes, task names, paths and resolved function names, never a raw address. **(c) Burst capacity** (rule 44; **FAILED on RC8** 25a31d0 in (b): route TLS session #348 collapsed three times in about 2 s, the third dip began while the one snapshot slot still held the second's capture, which loop() was printing, and `airradar_heaptrap_overflow_total` ended at **2**; written before the fix, rule 27). **Bench**, the self-test image of (a), after (a): three bursts, each 30 s after the previous one's lines (or (a)'s) have all printed, and once no network task is busy and the TLS slot is free, or 60 s later regardless. Each prints `[heap] selftest: burst P (N dips): start` and forces the N dips of pattern P back to back, each held until the sampler has its episode and capture (or 20 ms when no slot can be had) and released until the episode is over; loop() prints nothing until the burst is done. An `s` dip is shallow: the fill stops at most 1 KB under 14,336 and the edge is taken under 16,384, so it cannot earn a deeper capture. A `D` dip is deep: after its edge capture the fill goes on to 4 KB under the edge's free (at most 1 KB further, so about 9-10 K free), which earns exactly one deeper capture. Each burst's `done` line reads `[heap] selftest: burst P: done in T ms; episodes N, captures queued Q, overflow +O, deeper skipped +K`, and once it has all printed `[heap] selftest: burst P printed; dips_total D, overflow_total X (ring 0, slots S, print drops 0), deeper_skipped Y`. **Pass:** (1) `burst ssss`: **episodes 4, captures queued 4, overflow +0, deeper skipped +0**, T **under 150**; then, oldest first, each episode's whole `[heap] dip #E.1` block followed by its three `[heap] dip #E over` lines, E consecutive, with no line of one record between the lines of another; `printed; ... overflow_total 0 (ring 0, slots 0, print drops 0), deeper_skipped 0`. (2) `burst Dsss` (review round 1, M-1: with round 0's one held slot this read `captures queued 4, overflow +1`, the fourth episode with no capture): **episodes 4, captures queued 5, overflow +0, deeper skipped +0**, T **under 150**; the first episode prints `#E.1`, then `#E.2` (`largest n/a`, `blocks not read: a deeper capture`, `tasks not walked`), then its three `over` lines, and each of the other three its `#E.1` block and its `over` lines; `printed; ... overflow_total 0 (ring 0, slots 0, print drops 0), deeper_skipped 0`. (3) `burst sssssssDs` (the capacity: eight captures can wait, and the eighth episode's deeper capture finds no spare slot): **episodes 9, captures queued 8, overflow +2, deeper skipped +1**, T **under 300**; episodes one to seven print as in (1); the eighth prints its `#E.1` block and its first `over` line ends `; 1 deeper capture skipped`; the ninth prints **nothing** (its capture found no slot and its end record found the eight earlier ones still waiting: the two losses); `printed; dips_total D, overflow_total 2 (ring 0, slots 2, print drops 0), deeper_skipped 1`, with D equal to (a)'s 1 plus 17. (4) `/metrics` afterwards: `airradar_heaptrap_overflow_total` **2**, `airradar_heaptrap_deeper_skipped_total` **1**, `airradar_heap_dips_total` **18**. (5) No `[stall]` of 150 ms or more in `/api/stalls` other than each burst's own hold of T, across the bursts and their printing (up to about 8.5 s for (3)'s records at 40 lines a second), no reboot, and `airradar_heap_free` back within 2,048 of (a)'s B within 10 s of each burst. Further `alloc failed` lines during the deep dips (a Wi-Fi or lwIP request that met the low) are recorded, not failed, as in (a). A `captures queued`, `episodes` or `deeper skipped` other than the expected, or a burst whose records began printing before its `done` line, does not prove the capacity either way: record it and repeat. **RC9 soak:** (b) as written, with `airradar_heaptrap_overflow_total` at **0** (every edge, end, min capture, session, failure record and console line kept) and `airradar_heaptrap_deeper_skipped_total` recorded beside it (a non-zero value is not a failure: it is how many deeper captures a cluster's spare slots could not cover, and each end line names its own); a cluster of dips (two or more episodes within a few seconds) is recorded with its episode numbers, showing every one printed with its end record. |
| 33 | Network task stacks in internal RAM and the two-task cap (rule 45). **RC9** (e3a58ec) put all six stacks in PSRAM: (a) passed on mechanism (no 12,800 B block; route alone 68.2 → 55.2 K median, feeder + route 83.0 → 56.7 K, never more than 2 tasks), and **(b) failed**: the owner saw the whole screen wiggle in both of RC9's 10 min cloud sessions and in neither of RC8's, the second pair blind, with no 0 px stall on either image and more repaint on RC8. By the rule written before the run, **RC10 reverts the PSRAM stacks and keeps the cap**, the reaper, the deadlines and the metrics. Predictions written before any RC10 run (rule 27), from RC9's measured blocks plus 12,800 B per live task: route TLS alone **68.0 K** median, **80.2 K** max; feeder + route **82.3 K** median, **93.7 K** max (RC8 measured 68.2 / 81.4 and 83.0 / 93.5); a third task impossible while none is stuck; the 24 h `heap_min` **0-20 K**, central 3-8 K, and `heap_dips_total` **2-6**, because the cap does not touch the sub-10 ms cliff of 49-76 K inside about 1% of TLS sessions, which is what RC8's deepest dips (one task alive) were. **The cap alone cannot meet 30,000 B** | Configured panel with the USB serial console and a Web & API password. **(a) Bench, 1 h**: the heap-dip diagnostic rebased on this fix (`spike/heap-dip-diag-on-cap`), uploaded over USB with the `firmware/BUILD.md` command line (never the merged image, rule 28). Quote only `[hdiag]` lines: `[map]` lines carry tile URLs. **Pass:** (1) one walked **12,800 B** block (and one 368 B TCB) per network task that exists in every record, running or parked and not yet reaped (a parked task keeps both until loop() reaps it), and none left once the task is reaped; (2) baseline-diffed swing records, measured as RC9's 33(a) was: route alone median at most **74.8 K** and max at most **88.2 K**; feeder + route median at most **90.5 K** and max at most **103.1 K** (each prediction plus 10%); record all four and feeder alone; (3) at most **2** of `feeder`, `route`, `wx`, `iss`, `logo` and `mapfetch` in any record's busy set or task list while `airradar_net_tasks_stuck` is 0; (4) no `[net] ... not reaped` line, and `/metrics` at the end: `airradar_net_task_stuck_total 0`, `airradar_net_tasks_stuck 0`, `airradar_net_spawn_failed_total 0`, and `airradar_net_tasks_started_total` minus `airradar_net_tasks_reaped_total` equal to `airradar_net_tasks_alive` exactly, in the same scrape (all three are written and read in loop()), with `airradar_net_tasks_alive` 0-2 (this checks the reaper's bookkeeping, since all three come from the same slot table; (3)'s walked task lists are what prove the tasks themselves); record `airradar_net_spawn_deferred_total` (about 10-12 an hour expected). **(b) Shake**, on the RC10 release image, with RC8 as the visual control: 10 min on the cloud feed, the owner watching the panel throughout. **Pass:** no wiggle; no 0 px stall of **150 ms** or more in `/api/stalls` outside boot and a `[map]` write. Record every 0 px stall of 50 ms or more with its busy mask, and the session's `heap_min` (7-35 K predicted; not a pass value). `airradar_net_spawn_heap_shut_total` is expected to count here and is not a pass value: an ISS poll can fall inside a cloud feed's TLS session, and the ISS asks the heap check whatever holds the TLS slot. The stacks as the cause of RC9's wiggle are inferred by elimination, and this is the test: if RC10 wiggles, the stacks are exonerated (the revert stays) and the RC9 changes RC10 keeps, the cap and deferral, the reaper, the header deadlines and the weather retry, become the suspects, bisected one at a time on the bench. **(c) RC10 24 h soak**, with the RC7 and RC8 watchers, **judged on hard lines** (owner decision, 2026-11-24, after the cloud spike diagnostic on the 860c758 bench image (a commit on no public branch): one cliff in about 360 cloud TLS sessions, free about 46 K down to 1,340 B for about 5 ms during the feeder's TLS body, no failed allocation; the same shape is pre-existing on RC7 and RC8). **Pass:** the RC8 criteria (no reboot, crash, assert or Wi-Fi drop; `tls_shed` 0; no unexplained shake; the trap's armed line, never a self-test line, no stall the trap caused), plus `airradar_alloc_failed_total` 0, `airradar_heaptrap_overflow_total` 0, `airradar_net_task_stuck_total` 0 and `airradar_net_tasks_stuck` 0, `airradar_net_spawn_failed_total` 0, and `airradar_net_spawn_heap_shut` 0 at the end (a 1 means the latest heap check refused: read it again a minute later, and a 1 that stays is a fail). **Reported, not pass or fail:** `airradar_heap_min` and `airradar_heap_dips_total` beside RC8's soak on the same local feed (`heap_min` 2,700, 4 episodes in 664 TLS sessions), also per 1,000 sessions by `airradar_tls_conn` (rule 29: the same population over the same window), and `airradar_tls_low_sessions_total` (RC8: 5); `airradar_net_spawn_heap_shut_total` (a fetch the heap cannot afford is refused in loop() before its task exists and never reaches `tls_shed`; 0 or a few expected on the local feed); `airradar_net_spawn_deferred_total` (an upper bound; about 150-400 a day expected); and whether routes, weather, the ISS and logos fill in normally: no visible aircraft with an airline callsign without a route for more than 2 min while the route walk has lookups to do. If they lag, read `airradar_net_spawn_heap_shut`, its total and the largest free block first: the 33,648 B largest-block floor a spawn needs is the tight one (`docs/ROADMAP.md`). The 30,000 B `heap_min` floor moved to v7.4, with the cliff fix it waits for (ROADMAP: the TLS-session heap cliff). |
| 34 | The Wi-Fi RX pool bound (rule 46): **24** dynamic RX buffers, CSI off, so a received frame's buffer is 1,600 B instead of 2,212 B (1,728 B of heap instead of 2,432 B, confirmed on the bench) and the pool can hold at most about 44 K with companions instead of about 80 K. Round 1 moved it from 16 to 24 (security review M-1): the mDNS action queue alone holds 16, so 16 buffers could be pinned by mDNS. **Predictions written before any run of this image (rule 27).** They are re-derived for a release image from the two bench runs of the RX-bound diagnostic (`investigate-rx-blocks` §9 and §10: private working notes, not published): it has no `[hdiag]` walks, so every reading below is the boot line, `/metrics` or the heap trap. **Bench results, both overnight on the local feed:** at 16 buffers (118bd57, 91 min; this and cbbe070 are bench commits on no public branch) about **100 dropped frames an hour**, sampler low **42.5 K**; at 24 (cbbe070, 232 min) about **11 an hour**, sampler low **46.2 K**, worst TLS-session swing **96.8 K**, `nomem` **0**, the pool never above its cap, every drop a benign group burst, and no Wi-Fi health line failed at either size. Controls: RC10 on the same local feed (HIL 33(c)), and the bench runs, whose per-fetch timings (feeder, TLS handshake, at-cap coincidence) a release image cannot show | Configured panel with the USB serial console and a Web & API password, local feed unless an item says cloud, OTA from RC10 (never the merged image, rule 28). **(a) Validity, at boot (blocking):** serial prints `[wifi] rx pool 24 csi 0 len 1600 (static 4, tx 32, ampdu rx 1 win 8): bound`. In `/metrics`: `airradar_wifi_rx_bound 1`, `airradar_wifi_rx_state{state="bound"} 1` with the other five states `0`, `airradar_wifi_rx_init_error 0`, `airradar_wifi_rx_buffers_limit 24`, and `airradar_wifi_sleep 0` (rule 2). Any other line is a fail and the rest of the item measures nothing. **(b) It stays bound:** the same readings at the end of the run, and again after an access-point restart as in item 30 (the rejoin must not re-initialise the driver). **(c) The pool**, pass lines derived in `investigate-rx-blocks` §10.4 (the same private notes) **from overnight local-feed data, to be re-checked against the daytime cloud soak (i)**. `airradar_wifi_rx_buffers_peak` at most **24** throughout; more means the limit is not applied. `airradar_wifi_rx_full_total`, in **any 60-minute window**: **pass at 100 or fewer**; **investigate at 101-300** (read the burst rate and the health lines before deciding); **fail above 300, or on any rise while a health line of (f) fails** (a feeder poll over 1 s, a TLS error not explained by the WAN, a disconnect). Derivation (§10.4): the 24-buffer run's worst 60-minute window had 20 drops at 22.5 idle bursts an hour; the highest burst rate ever recorded is 72 an hour (RC10 run 1), 3.2 times that, which gives about 64; rounded up to 100 for clustering. `airradar_wifi_rx_at_limit_ms_total`: **at most 1,000 ms an hour** (measured 15 ms in 232 min at 24, 53 ms in 91 min at 16); this is the unicast-exposure reading, and 1 s an hour still puts only about 1-3 unicast frames at risk. `airradar_wifi_rx_nomem_total`: **0, and any increment is a fail**, with no allowance. It counts the driver's RX allocation failing below the cap, which is internal-heap exhaustion while receiving, the TLS cliff itself, and it stayed 0 over 323 min at 16 and 24. A rise is read like a trap dip: the capture, `/api/stalls` and a heap read at that minute. **(d) Idle heap:** `airradar_heap_free` on a quiet panel 10 min after boot is **147.5-152.0 K**, against RC10's ~146-147 K. Measured on the bench: 148.6-149.0 K, about +2.8 K on RC10, at both sizes. The dynamic count does not move this: dynamic buffers are allocated per frame. **(e) The floor, 2 h:** `airradar_heap_dips_total` **0**, `airradar_heap_dip_low_bytes` **0** and `airradar_tls_low_sessions_total` **0**. `airradar_heap_sampler_min_bytes` at the end is either **unchanged from its 10 min value** (a boot-set minimum such as the map load) or **at least 25 K**. The bench lows (46.2 K at 24, 42.5 K at 16) were overnight, with feeder windows of about 1 frame instead of 4, and are not comparable with RC10's daytime 29-32 K (§10.5), so 25 K stays the prediction until the daytime soak (i) measures it. **(f) Wi-Fi health, 2 h:** `airradar_wifi_disconnects_total`, `airradar_wifi_reconnects`, `airradar_cloud_failures_total` and `airradar_feed_parse_failures` all **+0**; `airradar_feed_local` **1** in every scrape; `airradar_tls_shed` 0. `airradar_feeder_runs` per hour within **3%** of RC10's on the same feed. A lower rate, with `full_total` rising steadily, is the signature of a pool too small for this network: unicast segments waiting for lwIP's retransmit. A route or weather slowdown alone is checked against the local feeder at the same minutes before the pool is blamed (an upstream outage did that to the mDNS control run, §8.4). **(g) 24 h soak:** the 33(c) pass lines unchanged, plus (a) and (c) at the end. Reported, not pass or fail, beside RC10's: `airradar_heap_dips_total` (predicted **0-1**, against 2-6), also per 1,000 sessions by `airradar_tls_conn`, and `airradar_heap_min`. **Why `heap_min` is looser here than the bench's F3** (code review L3): F3 predicted the allocator minimum at least 30 K, or equal to its 10-minute value, but on a bench image whose walk-based floor (F1, F2) carried the pass; it measured 45.6 K at 24. On a release image `heap_min` since boot includes the boot's own minimum: RC10 set 25.7 and 21.7 K at boot, and that hid the whole run (§8.4). So the release prediction is: **equal to its 10-minute value, or at least 10 K**, §10.3's floor at the worst coincidence (baseline 148.6 K, less the worst non-RX session seen, 94.1 K, less a full pool, 44 K). It is reported, because 33(c)'s hard lines (`alloc_failed_total` 0 and the rest) are what pass or fail a soak. **(h) The flood test, APPROVED by the owner** (security review M-1 and its round 2 residual R2-1), with an owner-controlled host on the owner's own network only, **each case run while a TLS session is active** (a route fetch or the cloud feed: a TLS socket held up to 9 frames on the bench, 12 in the mDNS run, §10.5): (1) an **mDNS multicast flood**, mDNS-addressed frames over 500 B to 224.0.0.251:5353; (2) **R2-1's idle TCP connections**: connections to the web server's port 80 that send full-size segments and never read, each able to pin about a window (4 frames) until the server reaps it; (3) **both together**. Record in each: feeder polls (`airradar_feeder_runs`), TLS and cloud failures, `full_total`, `at_limit_ms_total`, `nomem_total`, `buffers_peak`, `heap_sampler_min_bytes`, and the time from the flood's end to the next on-time feeder poll. **The flood tool, its exact rates and durations, and its pass lines are pending** (written separately, before the run, rule 27); none is fixed here. What the arithmetic expects: case (1) caps mDNS at about 18 of 24, leaving 6 buffers, so service degrades but does not stop and recovers on its own. If case (2) or (3) starves the feeder, §10.3 says **do not grow the pool**: bound what reaches mDNS, or lower the web server's accepted-client limit. **(i) Daytime cloud-feed soak** (owner-approved), on this image, at a busy hour: `nomem_total` 0, no trap dip, the sampler low above about **10 K** (§10.5), and (c)'s three lines re-checked against a busier LAN and a feeder window of 4. These readings are what (c) and (e) are re-checked against before the 24 h soak. **Failures and what they mean.** (a) reads `dyn` with `init_error 0`: something initialised the driver before `wifiRxBoundInit()`, or the library does not consume the field. Stop and compare the boot line's numbers with the bench run's. (a) reads `unread` with `init_error` non-zero: the pre-init failed, the core initialised unbounded, and nothing was read on purpose. Stop. (a) reads `layout`: the driver is not the one the offsets were decoded from (rule 46); stop. (b) reads `dyn` later: something deinitialised Wi-Fi; find it (rule 46 lists the calls, and `wifi-no-deinit` should have refused it). (c)'s `full_total` reads Investigate or Fail while (f) passes: read the burst rate first, since a noisier LAN shows here; the bench found the drops free at 100 an hour. Not testable on the panel without a deliberate deinit: `bound` turning `0` after a re-init (covered by the host tests, `wifi_rxpool_the_bound_holds_only_when_the_driver_says_so` and `wifi_rxpool_stats_do_not_count_a_reinit_s_counter_reset_as_refusals`) |

Items 16–34 are a summary. The full v7.3.0 HIL list, with every expected
value, is in the work-package reports and belongs in `docs/hil/v7.3.0.md`
when the RC is soaked.

A **replay feeder** would make several of these repeatable: a small host
tool that serves the harness scenarios as `aircraft.json`, including an
emergency squawk, an extreme-values set and malformed JSON. The panel's
feeder URL is pointed at it for the HIL run. It's a later-phase tool.

---

## 7. Independent review

**Who the reviewers are.** In this section "independent" and "separate" mean
independent of the builder. For v7.3.0 every reviewer was a separate Claude
Code review session that did not build the code it read, working to the
process below, and every finding was re-checked until none above LOW was
open. This is not a third-party audit. The findings the documents cite by id
are listed with their severity and status in
[`security/v7.3.0-review.md`](security/v7.3.0-review.md).

### 7.1 The flow

1. Work happens on a branch, with one git worktree per parallel task.
2. When the builder says it's done, a **separate security reviewer** (for
   v7.3.0, a Claude Code review session that did not build the code) reads
   the diff and doesn't edit anything. Each finding gets a rank (CRITICAL,
   HIGH, MEDIUM or LOW), a `file:line`, a failure scenario and a fix.
3. The builder fixes the findings **test-first**: each fix comes with the
   test that would have caught it.
4. The **same reviewer re-checks** the fixes. This repeats until nothing
   CRITICAL, HIGH or MEDIUM is open. LOW findings are fixed or written down
   with a reason.
5. A code review (correctness, the threading contract, the `CLAUDE.md`
   rules) runs alongside the security review. For UI changes, a design
   review uses the harness.

### 7.2 What counts as security-sensitive here

These always get the independent security review, whatever the size of the
change:

- **Network input parsing:**
  - the feeder JSON (plain HTTP on the LAN, and the cloud fallback);
  - adsbdb, Open-Meteo and open-notify (the last is plain HTTP on purpose,
    so it is MITM-able);
  - Esri JPEG tiles and logo PNGs, decoded on the device;
  - MQTT;
  - any buffer, `strlcpy`, `snprintf` or ArduinoJson capacity change in these
    paths.
- **The web console and API:**
  - `authed()`, the Host allowlist and the Origin check (rule 15);
  - form and JSON validation (rule 30);
  - HTML escaping;
  - `/api/probe`, which fetches an arbitrary `http://` URL from the device:
    a LAN request-forgery primitive by design, guarded only by `authed()`;
  - `/api/heapwalk`, which returns heap block **contents**;
  - `/screen.bmp`, which shows whatever the panel shows.
- **Credential storage:** NVS keys `pass`, `ppass` and `mqtturi`, the
  blank-secret rule (rule 14), redaction (`mqttUriRedacted`), and the rule
  that a secret is never served back.
- **OTA and update paths:** `/update`, `Update.*`, partition and boot-slot
  handling, and anything in the release pipeline that produces images.
- **The web flasher supply chain:** ESP Web Tools, the manifest, the
  `flasher/*.bin` files, the Pages configuration and the release workflow.

**Hardware-risk changes** are this project's equivalent of "device control",
and they get review plus an HIL pass:

- anything that writes flash (rule 22);
- anything that changes boot order (the harness README records a probe
  build that boot-looped the panel before OTA came up);
- anything that changes how the merged image is built.

**Where the first security review should start.** *Done for v7.3.0: it
started here. The first two are fixed (refuse until a password exists; the
upload's credentials are checked in the request gate before the body is
read). NVS stays in plain form (§5.1). Kept below as the record of what it
was handed.* These are observations, not verdicts, because finding the
verdict is the reviewer's job:

- The Web & API password defaults to empty, and with it empty `authed()`
  admits any LAN client that passes the Host check. That includes `/update`
  and `/api/heapwalk`. A direct LAN client chooses its own `Host` header.
- `handleUpdateUpload` checks `authed()` only at `UPLOAD_FILE_START`. Later
  chunks rely on `Update.write()` refusing to write when `Update.begin()`
  never ran.
- Credentials sit in NVS in plain form; see §5.1.

### 7.3 The leak hunt

Before anything is published (a release, a README image, a baseline, a
fixture, an HIL record), a separate pass checks for personal data. It covers
all text, fixtures and image metadata, and **what the screenshots actually
show**:

- **Never publish a device capture.** `/screen.bmp` renders the map
  ground around the owner's location, with the bearing bezel centred on it,
  so a panel screenshot is a map of where the owner lives. Worse, it carries
  real traffic, a date and a time, and per-aircraft distances: anyone with
  public ADS-B history can look up those callsigns at that minute and
  intersect the distance circles at the receiver. Redacting the map does not
  help. Every `docs/img/` image is a harness render on synthetic traffic at
  the demo location (`desktop/demo_home.h`), and `desktop/README.md` has the
  commands.
- **Console screenshots** are rendered from the firmware's own page builders
  with placeholder values and a mocked `/api/state`, never captured off the
  device. Coordinates in any capture are the demo location, never rounded
  real ones: two decimals is still about half a kilometre.
- **Feeder captures and logs** reveal the receiver location from aircraft
  positions alone.
- **Metadata:** EXIF/GPS, and absolute paths in generated files (the
  `font_*.c` headers today).

The private identifier list the hunt and the policy test use lives
**outside** the repo (§4.11).

### 7.4 Review checklist for firmware changes

These come straight from `CLAUDE.md`, and a reviewer checks them on every
change:

- **Threading:** LVGL, `g_tracks` and NVS are touched in loop context only.
  Tasks snapshot their inputs, write `g_pending*` under `g_dataMux` and set
  the ready flag last.
- **Tasks:**
  - `tlsGateOpen()` is checked before the spawn (rule 11);
  - no RAII object shares a scope with `vTaskDelete(NULL)` (rule 17);
  - one in-progress flag per task kind.
- **Rendering:**
  - every dynamic LVGL write is change-cached, flags included (rule 8);
  - no runtime z-order change (`lv_obj_move_foreground()`,
    `lv_obj_move_to_index()`) under a large parent; z-order comes from
    creation order at build. The only runtime raises are the legend and
    the OTA notice, which repaint the whole screen anyway (rule 19);
  - a blip holder bounds its children (rule 12).
- **Flash writes:** frequency, not size, is the cost (rule 22), and since
  v7.3.0 nothing but the map cache writes FATFS while the panel runs
  (`fatfs-owner`). A new write path needs a reason that beats a
  whole-screen shake, and states its rate.
- **Instrumentation:** every new counter is incremented somewhere (rule 18).
- **Units** convert only at the point of drawing. Altitude, ground speed and
  vertical rate never convert.
- **Cache keys** cover the recipe (rule 24).

---

## 8. Integration and release flow

1. CI is green on the **branch tip**, checked by its full SHA.
2. Merge with `--no-ff`, with the message written to a file and passed by
   `-F`.
3. CI on `main` is verified by the **full merge commit SHA**, not by "the
   latest run".
4. Tag `vX.Y.Z` (matching `AR_VERSION`), then run the release flow (§5).

**`main` is production.** Pages serves the installer (`flasher/`), the
licence texts and a small root page from `main`, and nothing else from the
repo, so a merge that changes the flasher page, its binaries, the root page
or `_config.yml` is a deploy to every future visitor. No merge, tag, release
or device flash happens without the **owner's OK**.

**Deploying to the owner's panel** is an OTA upload. It's done by a script,
never by hand:

1. Record the current version and `/metrics` (no secrets are served, by
   design).
2. Upload `airradar-ota.bin`.
3. Wait for the reboot, then verify:
   - the version in `/api/state` (`/metrics` serves no version);
   - that the feed is live and the track count is plausible;
   - heap above the floors;
   - no new `/api/stalls` signature.
4. If a check fails, OTA the previous release's `airradar-ota.bin` back.
   The prebuilt bootloader does enable app rollback, but the core confirmed
   every image before `setup()` until v7.3.0 overrode that (`CLAUDE.md` rule
   31). From v7.3.0, an image that resets before it is confirmed returns to
   the previous one by itself. One that boots and misbehaves still needs the
   manual OTA back, and only a signed image is accepted.

The owner is told in advance what the deploy will trigger. For example, the
Home Assistant MQTT entities go unavailable during the reboot.

**Soak before the public installer moves.** A release candidate runs
unchanged on the owner's panel before `flasher/` is updated:

- at least 24 hours;
- 7 days for changes to tasks, TLS, heap, flash writes, OTA or
  authentication.

A fix that touches OTA, authentication or network parsing restarts the soak.

---

## 9. CI runners

- **GitHub-hosted runners (`ubuntu-24.04`) for everything, for now.** The
  repository is public, so standard hosted runners cost no Actions minutes.
  That removes the main reason for self-hosting.
- **Self-hosted option:** the owner has self-hosted runners with the label
  `oob-ci`. If they are ever used here (for example for long nightly fuzz
  runs), jobs pick the runner from a repo variable, with hosted as the
  fallback:

  ```yaml
  runs-on: ${{ github.event_name == 'pull_request' && 'ubuntu-24.04' || vars.CI_RUNNER || 'ubuntu-24.04' }}
  ```

  - **Pull requests always stay on hosted runners.** Fork code never runs on
    the owner's hardware. GitHub advises against self-hosted runners on
    public repositories for exactly this reason, so in addition, require
    approval for workflows from outside contributors.
  - Releases are always built on hosted runners.
  - Runners are registered per repository on a personal account. Using them
    here means registering this repository too, or moving the repositories
    into an organisation and sharing a runner group.
- Long suites (fuzzing, the baseline matrix) are split by measured time, not
  by count.

---

## 10. Working with agents

- Independent parts run in parallel, each in its own worktree and branch,
  with explicit file ownership. For example, logic extraction for `web.cpp`
  and the flasher tests have no files in common.
- Side branches merge into the integration branch, and the integration
  branch merges to `main` through §8.
- Briefs state the hard constraints:
  - push the branch only;
  - no merge, tag, release or workflow dispatch (the orchestrator runs CI);
  - **no flashing, OTA or HTTP calls to any device**;
  - no access to the owner's network;
  - no real feeder data, coordinates or screenshots from the panel.
- Every claim in a report is checked before it is relayed: CI by full SHA, a
  reproduction, or a direct look at the file or image.

---

## 11. Adoption plan

The effort figures are rough, in focused working days. Each phase ends with
its gates blocking on `main`.

| Phase | Content | Effort | Exit |
|---|---|---|---|
| **0** | This document and the `CLAUDE.md` section. The owner decides on: the OTA password/signature question (§5.1), the vendoring of ESP Web Tools, and Pages from the branch vs from Actions. | done / 0.5 | Decisions recorded |
| **1** | CI foundation: the workflow skeleton (SHA-pinned actions, minimal permissions); actionlint, shellcheck, ruff; gitleaks (full history once); `ci/pins.env` plus the arduino-cli compile with the warnings baseline; size budgets; the merged-image and manifest test; `tools/policy-check.sh`, started in v7.3.0 (identifiers, neutral defaults, untracked internal docs, version consistency, pins sync, licences and SPDX); fixing what the policy test finds (the `font_*.c` paths, the notices path, three SPDX headers); the harness built on Linux with a headless render of every scenario as a smoke test, plus the `make shots` fix. | 3–4 | All of the above green and blocking |
| **2** | The logic layer and unit tests: extract the §3.1 candidates, starting with the `web.cpp` validators, `mqttParseUri` and the feeder parser; doctest; ASan + UBSan; the 32-bit build; the coverage gate at 80% per file; the §3.3 regression tests. TDD applies to all new code from here on. | 4–6 | Coverage gate blocking |
| **3** | The deterministic harness and baselines: a frozen clock, the pinned container, baselines for every scenario, screen and unit system, the regeneration workflow input, and repaint budgets. | 2–3 | Baselines and repaint budgets blocking |
| **4** | Flasher and analysis: vendor ESP Web Tools, add the CSP; Playwright smoke, axe, phone widths and the CSP-violation test; cppcheck and clang-tidy with baselines. | 2–3 | Gates blocking; the flasher makes no third-party requests |
| **5** | Fuzzing and releases: libFuzzer targets and a synthetic corpus, PR and nightly runs; the release workflow (CI build, `SHA256SUMS`, cosign, provenance, SBOM, notices archive, draft release); `docs/VERIFY.md` and its sync test; the advisory watch; Renovate. | 3–4 | The first CI-built, signed release, verified by following `VERIFY.md` |
| **6** | Ongoing: the HIL record per release; the first full independent security review of the existing code (§7.2); the replay feeder; a host render of the web console for Playwright and axe, and an XSS test with hostile setting values. | per release | — |

**Where v7.3.0 left this plan.**

- **Phase 0:** done, with all three decisions made:
  - OTA: refuse until a password exists, and signing (§5.1);
  - ESP Web Tools: vendored;
  - Pages: still from the branch root, narrowed since by a root
    `_config.yml` to the installer, the licence texts and a small root page.
- **Phase 1:** partly done. `tools/policy-check.sh` exists, the font paths
  and the notices path are fixed and `make shots` renders every scenario. The workflow, lint,
  pins file, compile gate, size budgets and licence checks do not exist yet.
- **Phase 2:** largely done for new code. 52 `logic/` files, 585 + 44 host
  tests under ASan + UBSan, every file at 96% of lines or more, and
  `cov_floor.sh` fails the run below 80% (§1). Not done yet: the 32-bit
  build, and the §3.1 extractions that are still `static` in `web.cpp` and
  `feeder.cpp`.
- **Phase 4:** the flasher half is done. ESP Web Tools is vendored, the page
  has a CSP, and there are Playwright tests for the flasher and the
  console. axe and static analysis are not.
- **Phase 6:** the first full independent security review has happened (§7),
  its re-check pass is done, and v7.3.0 is the first release with a HIL
  record ([`hil/v7.3.0.md`](hil/v7.3.0.md)).

The review also left open items that a test cannot settle yet. They are
listed in [`ROADMAP.md`](ROADMAP.md) under "Open from the v7.3.0 review". Some
of them affect testing:

- The WebServer slow-client residue and the local feeder's header phase
  (the one fetch left without a header deadline) can only be shown on
  hardware (item 19 above, and the drip-server item in the v7.3.0 HIL
  list), not on the host.
- A 404-route expiry, if one is built, needs a host test of the record format
  first.
- The history rewrite ran on 2026-11-28 and was verified by its own
  procedure, not by this gate set: the tree of `main` was unchanged, a fresh
  leak sweep came back clean, and every stripped blob was gone.

Total to the end of phase 5: about **two and a half to four weeks** of
focused work. Phases 1 and 2 give most of the protection; phase 1 alone
would have caught the rule 28 installer and the scenario that `make shots`
never renders.
