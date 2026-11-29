<!-- This pull request is public. Leave out panel photos and captures, serial
     logs, coordinates, IP addresses, network names and your feeder's URL.
     A security problem goes through SECURITY.md, not a pull request. -->

## What and why

<!-- What this changes, and the problem it solves. Link the issue if there is one. -->

## How it was tested

<!-- Name the cheapest layer that can show the change, and use it first:
     host unit test, then the desktop harness, then a policy or image test.
     Say which test failed before the change and passes after it. -->

- [ ] `make -C tests/host test`
- [ ] `make -C desktop shots` (if a screen changed)
- [ ] the browser tests in `tests/web/` (if the console or the installer changed)
- [ ] on a panel: <!-- what you checked, or "no panel" -->

## Checklist

- [ ] `tools/policy-check.sh` is clean.
- [ ] No panel captures, coordinates, addresses, network names or host paths, in the files or in the commit messages.
- [ ] I did not flash a configured device with the merged (first-install) image. It erases every setting (`CLAUDE.md` rule 28).
- [ ] Each commit is signed off (`git commit -s`), as [`CONTRIBUTING.md`](https://github.com/MrRonco/AirRadar/blob/main/CONTRIBUTING.md#licence) asks.
