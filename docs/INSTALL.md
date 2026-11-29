# Installing and updating AirRadar

The first install, the first boot and later updates. The README's
[Quick start](../README.md#quick-start) is the short version.

## One-click install (recommended)

Open the **[web flasher](https://mrronco.github.io/AirRadar/flasher/)** in Chrome or Edge, plug in USB-C, hit **Install**. It
writes a merged image — bootloader, partition table and app — so there is nothing else
to configure. The installer page loads nothing from other sites; GitHub, which hosts
it, logs visitors' IP addresses.

> [!TIP]
> If the flasher reports *"No serial data received"*, flip the **UART slide switch** on
> the board. It has caught everyone at least once.

> [!WARNING]
> The one-click image is a **first-install** image. Running it on a device you have
> already set up erases NVS — every setting, including the Wi-Fi password, which is
> never recoverable because the web UI is designed not to serve it back. To *update* an
> existing device, use OTA instead: see
> [Updating an installed device](#updating-an-installed-device).

## First boot

A new or erased panel walks you through setup, one screen at a time, each marked
*SETUP 1 OF 4* and so on. The close button and the keyboard's own close key (bottom
left) always go **back one step**, never out. The main screen opens only once a Wi-Fi
network is stored (the panel stores one when it connects to it) and a location is
saved. If the power goes after the location step, the next boot goes straight to the
main screen; the password and feeder URL are still in Settings.

<div align="center">

<img src="img/first-run.png" width="880" alt="The four first-run screens in a two-by-two grid. Top left, Wi-Fi, setup 1 of 4: a list of networks with RESCAN and OTHER buttons. Top right, Coordinates, setup 2 of 4: latitude and longitude fields over a numpad. Bottom left, Web & API password, setup 3 of 4: a field over a keyboard, with SKIP. Bottom right, Feeder URL, setup 4 of 4: the default URL over a keyboard, with SKIP">

<sub>The four setup screens in step order, left to right and top to bottom, rendered in the
<a href="../desktop/README.md">desktop harness</a> from an erased state. The network names are the
harness's own.</sub>

</div>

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
   password changes ([why](WEB_CONSOLE.md#access-and-the-web--api-password)). The first password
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

## Updating an installed device

> [!WARNING]
> Never use the web flasher on a panel that is already set up: it writes a
> first-install image, which erases every setting. Updates go over the network.

1. **Download `airradar-ota.bin`** from the
   [latest release](https://github.com/MrRonco/AirRadar/releases/latest). It is the
   signed image, and from v7.3.0 on a panel accepts nothing else over the network.
2. **Upload it.** Open `http://airradar.local/`, log in as `admin` with your Web & API
   password and use the **Firmware** section, or:

   ```bash
   curl -u admin -F "update=@airradar-ota.bin" http://airradar.local/update
   ```

   A panel with no password answers 403: set one on the panel first (Settings ›
   Network › Web password).
3. **Wait.** The panel goes black and shows **UPDATING FIRMWARE** for up to 2 minutes,
   then restarts on the new version. **Keep it powered, and do not save Wi-Fi or
   network settings, until it has been back on Wi-Fi for about 15 s** (2 minutes if it
   cannot join). Until then, a reset returns it to the previous version.

An update keeps your settings.

> [!NOTE]
> **Coming from v7.2.6 or earlier:** older versions accept any image, and they ignore
> the signature block on a signed one, so v7.3.0's `airradar-ota.bin` installs on them
> the usual way. Every update after that must be signed. That first update is the
> unprotected one: until v7.3.0 has confirmed itself, a reset brings back v7.2.6, which
> accepts any image. **Keep the panel powered until it has been back on Wi-Fi for about
> 15 s** (two minutes if it cannot join); if it comes back on v7.2.6, upload v7.3.0
> again.
>
> Afterwards:
> - **Set a Web & API password on the panel** if you had none (Settings › Network ›
>   Web password). Until you do, the panel shows *WEB CONSOLE OPEN* and the console
>   refuses firmware updates and Wi-Fi, network, MQTT, feeder-URL and password
>   changes. A password shorter than 8 characters, set before v7.3.0, keeps working;
>   it just cannot be set again.
> - **A map cached by an earlier version is not shown.** The first Esri fetch for each
>   range overwrites it in place. Until then the scope draws on the plain dark ground.
>   Nothing is deleted or written at upgrade.
> - **Settings has four tabs:** Radar, Display, Network and System.
> - **Airline logos and routes are fetched again after every reboot.** They are kept
>   in RAM only, because every flash write shakes the screen.
> - The first-run screens do not appear: a panel that is already set up never sees
>   them ([First boot](#first-boot)).
>
> The rest of what changed is in the
> [v7.3.0 release notes](https://github.com/MrRonco/AirRadar/releases/tag/v7.3.0).

<details>
<summary><b>If the upload is refused, and why the screen goes black</b></summary>

<br>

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

</details>

### Builds of your own

**Building your own firmware:** your build is not signed with the release key, so a
v7.3.0 device refuses it over the network. Flash it over USB instead
([`firmware/BUILD.md`](../firmware/BUILD.md)). If you want OTA for your own builds,
`tools/ota-keygen.sh` makes your own key and public-key header, and
`tools/ota-sign.sh` signs with it. A device running that build then accepts only
your key, not the project's releases.

## From source

See [`firmware/BUILD.md`](../firmware/BUILD.md) for exact steps: the toolchain,
the one build-and-flash command and the checks it runs on the linked image.

BUILD.md is written for macOS, where the board's serial port is
`/dev/cu.wchusbserial*`; on Linux it is usually `/dev/ttyACM0` or `/dev/ttyUSB0`.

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

If a build of your own misbehaves:

| Symptom | What to check |
|---|---|
| Black screen or a boot loop after a build of your own | PSRAM must be **OPI** (`PSRAM=opi` in the FQBN). |
| `airradar_dns_redirect_missing 1`, or reboots on a Wi-Fi rejoin, after a build of your own | It was built from a stale build folder without the DNS fix. Rebuild with `--clean` ([`firmware/BUILD.md`](../firmware/BUILD.md)). |
| The caches never mount (`airradar_fs_ok` reads 0) | Erase the cache region only, as [`firmware/BUILD.md`](../firmware/BUILD.md) §E.7 says; settings are kept. |

The rest of the symptoms are in the README's
[Troubleshooting](../README.md#troubleshooting) table.
