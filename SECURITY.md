# Security policy

AirRadar is a LAN appliance with a web console, an HTTP API and network
firmware updates, so a security bug in it can matter to anyone running one.
Thank you for reporting one privately.

## Supported versions

| Version | Supported |
|---|---|
| 7.3.x | Yes |
| 7.2.6 and earlier | No. They accept unsigned firmware over the network and lack the console protections v7.3.0 added. Update to the latest release. |

The legacy v6 sketch at the repo root (`AirRadar.ino`) is a reference copy
that is never released or supported. Do not flash it (see the README's
*Repo layout*).

## Reporting a vulnerability

Report it through GitHub's private vulnerability reporting: on this
repository's **Security** tab, choose **Report a vulnerability**
([direct link](https://github.com/MrRonco/AirRadar/security/advisories/new)).
Please do **not** open a public issue, discussion or pull request for it.

Include:

- the firmware version (Settings › System on the panel, or the console's
  footer) and how it was installed (web flasher, signed update, or a build
  of your own);
- what an attacker needs (same LAN, a password or not, physical access);
- the steps or a minimal request that shows it, and what happens.

**Leave out anything that locates you or your panel.** No photos or
screenshots of a panel, no `/screen.bmp` captures, no `/api/state` output, no
real feeder data, coordinates, IP addresses, network names (SSIDs) or host
names. A capture with the clock on it is enough to find a receiver. Use
made-up values; `airradar.local` and a documentation address are fine.

This is a one-person project, so replies are best effort. A confirmed issue
is fixed in a signed release, and you can be credited in its release notes
if you would like to be.

## Scope

In scope: the web console and API (authentication, the Host and Origin
checks, rate limits, request bounds, escaping), OTA and `/update`
(signature checking and rollback), the parsing of anything fetched from the
network (feeder, cloud fallback, routes, weather, ISS, map tiles, logos),
credentials and their storage, and the web flasher page and the binaries it
serves.

Already known and written down, so not new findings unless you can go
further than the write-up: the items under "Open from the v7.3.0 review" in
[`docs/ROADMAP.md`](docs/ROADMAP.md), and these:

- the web console is plain HTTP, so the Web & API password and everything
  the console shows cross the LAN unencrypted
  ([`docs/WEB_CONSOLE.md`](docs/WEB_CONSOLE.md#access-and-the-web--api-password));
- without a password, the console still shows the Wi-Fi network name, the
  address settings and the feeder and MQTT hosts;
- fetches use TLS without certificate checks;
- settings in flash are not encrypted, so anyone with the board and a USB
  cable can read them;
- the feeder on your LAN is trusted;
- a client on the LAN that sends its request head slowly, in many small
  segments, might hold Wi-Fi receive buffers and slow the feed (R2-1b, LOW,
  not tested in v7.3.0; see the known limitations in
  [`docs/HISTORY.md`](docs/HISTORY.md)).
