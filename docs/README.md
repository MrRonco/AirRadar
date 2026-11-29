# Documentation

The [README](../README.md) says what AirRadar is and how to install it. This folder
holds the detail. Each document is listed with who it is written for.

## Use it

| Document | For | What it holds |
|---|---|---|
| [INSTALL.md](INSTALL.md) | user | The one-click install, the four first-boot screens, updating over the network, and building from source. |
| [SCREENS.md](SCREENS.md) | user | Each panel screen, with what its marks mean. |
| [WEB_CONSOLE.md](WEB_CONSOLE.md) | user | The web console and API: who can reach what, every endpoint, Home Assistant, and each `/metrics` series. |
| [HARDWARE.md](HARDWARE.md) | user, builder | What to know before you buy the board; then the pin map, panel timings and touch reset sequence. |
| [VERIFY.md](VERIFY.md) | user | How to check a downloaded image against its checksum and its signature. |
| [CHANGELOG.md](../CHANGELOG.md) | user | What each version changed, in a few lines. |

## Understand it

| Document | For | What it holds |
|---|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | builder | Threading, rendering and the caches, the bugs that shaped the code, and the repo layout. |
| [V7_PORT.md](V7_PORT.md) | builder | The v7 port's module tree and its findings, kept as they were found. |
| [HISTORY.md](HISTORY.md) | user, builder | Each version's story, wrong turns included, oldest first. |
| [ROADMAP.md](ROADMAP.md) | user, builder | What is next, what is parked and what is known to be unsolved. |
| [security/v7.3.0-review.md](security/v7.3.0-review.md) | user, maintainer | Who reviewed v7.3.0 and how, and each finding the documents cite. |

## Build and maintain it

| Document | For | What it holds |
|---|---|---|
| [firmware/BUILD.md](../firmware/BUILD.md) | builder | The toolchain pins, the build-and-flash command and the release build. |
| [desktop/README.md](../desktop/README.md) | builder | The UI harness: the firmware's screens on a Mac, with no board, and how the published images are made. |
| [CONTRIBUTING.md](../CONTRIBUTING.md) | builder | What to read first and how to send a change. |
| [SECURITY.md](../SECURITY.md) | user, builder | How to report a security problem privately. |
| [TESTING.md](TESTING.md) | maintainer | How changes are tested and reviewed, the gates, and the release flow. |
| [hil/v7.3.0.md](hil/v7.3.0.md) | maintainer | The hardware-in-the-loop record for v7.3.0. |
| [flasher/README.md](../flasher/README.md) | maintainer | The web installer: what it is made of and how it is tested and released. |
| [CLAUDE.md](../CLAUDE.md) | maintainer | The engineering contract: the numbered rules, the threading contract and the conventions. |

The images in [`img/`](img/) are desktop-harness renders at a public demo location,
never captures of a real panel.
