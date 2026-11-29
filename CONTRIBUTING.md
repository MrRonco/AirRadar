# Contributing

AirRadar is maintained by one person, so the most useful contributions are
bug reports with the details the issue form asks for, and small, focused
changes. Whatever you post, issues included, is public: leave out panel
photos and captures, serial logs, coordinates, IP addresses, network names
and your feeder's URL. For anything larger, open an issue first so we can agree on the
approach before you spend time on it. Security problems go through
[`SECURITY.md`](SECURITY.md), never a public issue. Everyone taking part is
expected to follow the [code of conduct](CODE_OF_CONDUCT.md).

## No board? You can still help

Two parts of the project run on a Mac, with no panel attached:

- **The host tests** build the firmware's logic layer
  (`firmware/AirRadar/src/logic/`) and run it under ASan and UBSan. Parsing,
  validation, the web access rules and the schedulers are all there.
- **The desktop harness** (`desktop/`) compiles the same screen code as the
  firmware against SDL2. It renders every screen and scenario to `desktop/shots/`
  and runs behaviour checks that drive the real screens.

```bash
make -C tests/host test    # the host unit tests
make -C desktop shots      # harness renders, then its behaviour checks
```

Both use the ArduinoJson and LVGL copies in your Arduino library folder, the
ones [`firmware/BUILD.md`](firmware/BUILD.md) installs, and the harness needs
SDL2; "Before you open a pull request" below has the details. A layout fix,
a new test for a parser or a clearer sentence in the docs can be done and
checked this way. What the harness cannot show is anything about the panel
itself: its memory bus, its colour or its touch.

## Read these first

- [`CLAUDE.md`](CLAUDE.md) is the engineering contract: the non-negotiable
  rules (each one a real debugging session), the threading contract and the
  conventions. Most of them describe this board's hardware, and a change
  that breaks one usually works on the bench and fails on the panel. You do
  not need to read all of it first. Start with its rules index, then read
  [Threading contract](CLAUDE.md#threading-contract) and
  [Conventions](CLAUDE.md#conventions), and the rules the index points you to
  for the code you are changing.
- [`docs/TESTING.md`](docs/TESTING.md) is how changes are tested and
  reviewed, and which gates exist.
- [`firmware/BUILD.md`](firmware/BUILD.md) has the exact toolchain pins and
  the build command. Keep `--clean` and the DNS-lock check in it.

## The short version of the rules

- **Test first.** A bug fix starts with a test that fails without the fix,
  at the cheapest layer that can show it.
- **New logic goes in `firmware/AirRadar/src/logic/`**: plain C++ with no
  Arduino, FreeRTOS or LVGL includes, with host tests in `tests/host/` in the
  same change and at least 80% line coverage per file.
- **Change-cache every LVGL write** and keep network work in its task
  (`CLAUDE.md`, threading contract).
- **Nothing personal in the repo.** No credentials, coordinates, IP
  addresses, network names, host paths or panel captures. Fixtures are
  synthetic, and images come from the desktop harness at its demo location.

## Before you open a pull request

The host tests and the harness use the libraries `BUILD.md` installs
(ArduinoJson and LVGL from `~/Documents/Arduino/libraries`; override with
`ARDUINOJSON=` or `LVGL=`). The harness also needs SDL2.

```bash
make -C tests/host test        # host unit tests, ASan + UBSan
make -C tests/host coverage    # fails below 80% of lines on any logic file
make -C desktop shots          # harness renders and behaviour checks
tools/policy-check.sh          # repo policy: identifiers, host paths, private IPs
gitleaks git .                 # secret scan
```

Run the browser tests in `tests/web/` if you touch the console or the
flasher. Say in the pull request which of these you ran, and what you
checked on a panel, if you have one.

Commit messages follow [Conventional Commits](https://www.conventionalcommits.org/)
(`fix(net): ...`, `docs: ...`), as the history does.

## Licence

AirRadar is GPL-3.0-or-later, and contributions are accepted under the same
licence. The generated font files stay under the SIL Open Font License 1.1;
see [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md).

By contributing you certify the
[Developer Certificate of Origin 1.1](https://developercertificate.org/) for
your change and license it under GPL-3.0-or-later. Sign each commit with
`git commit -s`.
