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
that is never released or supported. Do not flash it (see
[Repo layout](docs/ARCHITECTURE.md#repo-layout)).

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

**If you cannot use that form.** It needs a GitHub account, and this project
publishes no e-mail address. Open an ordinary issue that says only that you
have a security report, with nothing about the problem itself. You will be
invited to a private advisory and can give the details there. An issue needs
an account too: if you have none, ask someone who has one to open that issue
for you.

This is a one-person project, so replies are best effort. A confirmed issue
is fixed in a signed release, and you can be credited in its release notes
if you would like to be.

## How a confirmed issue is published

As a GitHub Security Advisory on this repository, when the release that fixes
it is out. To hear of one, watch the repository's
[Releases](https://github.com/MrRonco/AirRadar/releases) or look at its
[Security tab](https://github.com/MrRonco/AirRadar/security/advisories).

Good-faith security research on a panel you own, done within this policy, is
welcome and will not be pursued.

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
  not tested in v7.3.0; see the
  [known limitations](docs/HISTORY.md#known-limitations-in-v730) in
  `docs/HISTORY.md`).

### Out of scope

- **Other people's services and code.** The map tile provider, adsb.lol,
  adsbdb, Open-Meteo, open-notify and the airline logo pack are run by
  others, and ESP Web Tools, the Arduino core and ESP-IDF are maintained by
  others. A fault in one of them goes to its owner. How AirRadar handles
  what they send is in scope.
- **Physical access.** Someone holding the board can use its touchscreen,
  which is never locked, and with a USB cable can read its settings or write
  other firmware to it.
- **What the design trusts.** Behaviour whose only precondition is a place
  on the panel's network while no Web & API password is set, or possession
  of that password, is intended by design and is not a vulnerability, as far
  as [`docs/WEB_CONSOLE.md`](docs/WEB_CONSOLE.md#access-and-the-web--api-password)
  lists it. Anything that reaches further than that list is in scope.

## The v7.3.0 review

v7.3.0 was reviewed by separate Claude Code review sessions that did not
build the code. That is not a third-party audit. The reports are private;
[`docs/security/v7.3.0-review.md`](docs/security/v7.3.0-review.md) gives
every finding id the public files cite its severity, a one-line title and
its status.

## The firmware signing key

`/update` installs an image only if it is signed with the project's release
key (RSA-3072, RSA-PSS with SHA-256). The public half is in
[`firmware/AirRadar/src/svc/ota_pubkey.h`](firmware/AirRadar/src/svc/ota_pubkey.h).
Its fingerprint is the SHA-256 of the key in DER (SubjectPublicKeyInfo) form:

```
9be8ad57061396cfa954b5261d27f6a076716c01b474a8639a492d85b91007a9
```

Compute it yourself from a checkout:

```bash
sed -n 's/^ *"\(.*\)\\n"$/\1/p' firmware/AirRadar/src/svc/ota_pubkey.h \
  | openssl pkey -pubin -outform DER | shasum -a 256
```

- **A key change** ships as a release that devices accept under the old key
  and that carries the new public key. A fingerprint that changes any other
  way is a reason to stop and ask.
- **There is no revocation.** A panel trusts the key compiled into the
  firmware it runs. If the key leaked, it would stay usable against every
  panel that had not yet installed a release with a new key, and only by
  someone who also holds that panel's Web & API password.
- **If the key were lost,** v7.3.0 and later devices could be updated over
  USB only.

[`docs/VERIFY.md`](docs/VERIFY.md) shows how to check a download against this
key before you install it.
