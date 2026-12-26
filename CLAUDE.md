# trusted-firmware: working rules

> **Status: REFERENCE** · Last verified: 2026-12-24

`CLAUDE.md` and `AGENTS.md` carry the same text. Change both together.

## What this is

Generic microcontroller firmware in ANSI C (AVR first, with Cortex-M and ESP32
ports), its secure bootloader `tfw-boot`, OP-TEE trusted applications, and
`sdk/go`, the Layer 0 Go SDK that drives a device. What it builds, and each
feature's status: [docs/SPEC.md](docs/SPEC.md). The source layout:
[docs/development/building.md](docs/development/building.md#layout).

## Where the rules live

This page is a summary. The rules are in
[docs/development/](docs/development/); on a conflict, that page wins.

| Page | Rules on |
|---|---|
| [building.md](docs/development/building.md) | the images, the CI stages, every build |
| [testing.md](docs/development/testing.md) | the test tiers, the gates, the test standard |
| [coverage.md](docs/development/coverage.md) | what is measured, and the floors |
| [reproducible-builds.md](docs/development/reproducible-builds.md) | byte-identical images |
| [releasability.md](docs/development/releasability.md) | what a published file must not contain |
| [flashing.md](docs/development/flashing.md), [isp-route.md](docs/development/isp-route.md) | writing a board |
| [code-review.md](docs/development/code-review.md), [releasing.md](docs/development/releasing.md) | review and releases |

Standards are implemented from the copies in
[docs/reference/](docs/reference/README.md), which also lists by URL those that
cannot be copied.

## Build and test

```sh
make docker-build       # the toolchain images; MODULE_ENV_FILE=<file> for the private Go modules
make docker-ci          # make ci in the toolchain image
make ci                 # build, test, integration-test-host, security, in place
make docker-run CMD='make lint'   # one command in the toolchain image
make firmware BOARD=<board>       # one image, held to its size budget
make host-test          # the C unit tests; ./build/host/test_<name> runs one suite
make sdk-test           # the Go SDK against tfwsim, the firmware built for the host
make help               # every target
```

## Gates a change must pass

`CI Gate` is the one required check. `make ci` runs what it requires in place;
the Cortex-M, ESP32 and OP-TEE jobs run in CI beside it.

- `make build`: every board at every tier inside its flash and RAM budget
  (`size-check`), and reproducible images (`reproducible-check`).
- `make test`: unit tests, the sanitizers, `verify-vectors`, and coverage of
  90 % for the C sources measured and for each Go package.
- `make integration-test`: the AVR images under simavr, the SDK and `xkms/`
  against the simulators.
- `make security`: `lint`, `sdk-verify`, `verify-vendor`, `releasability` and
  the Go analyzers.
- `make deps-check`, run on its own: no pin behind its latest release without
  its reason in place (`HELD_<NAME>` or a `held:` comment).

A stage whose tool is missing fails; it never skips. No gate needs hardware.

## Board and build switches

`BOARD=<name>` picks a directory under `boards/` (default `atmega328p`); its
`profile.mk` sets the defaults of the rest.

| Switch | Meaning |
|---|---|
| `CRYPTO` | the crypto tier, one of the board's `BOARD_TIERS` |
| `ETH=1`, `ETH_CHIP`, `DHCP=1` | the WIZnet Ethernet transport, its controller, the DHCP client |
| `ETH_MAC=1` | the STM32H5's own Ethernet MAC |
| `APP_DIR` | the application to link |
| `PROVISION=1` | the provisioning image, never a production one |
| `BOOT_TIER`, `BOOT_MEASURE`, `BOOT_SIG`, `BOOT_OTA`, `BOOT_STORE` | the `tfw-boot` row ([secure-boot/cli.md](docs/secure-boot/cli.md)) |

## Code rules

- Command ids and status codes extend; they never renumber.
- The wire vectors are literals. A failure of `make verify-vectors` is a wire
  break, not a test to update.
- The HAL is substituted at link time, never through a vtable. Only the HAL
  directories touch a register (`lint-arch-leak`).
- A preprocessor conditional is allowed only in `include/tfw/`, a board's
  `board_profile.h`, `src/core/commands.def` and the HAL directories
  (`lint-conditionals`). Elsewhere, include or leave out a whole file.
- A board is data. Adding one touches nothing under `src/`, unless the part
  lacks a peripheral the HAL assumes.
- No `__DATE__` or `__TIME__`, and no blocking delay in the firmware.
- `sdk/go` has no in-house dependency (`sdk-verify`).
- This repository keeps no registry, store, update server or private key.
  Verifying evidence, and the certificate profiles, are go-xkms's.
- A test waits on a condition with a bound, and never sleeps. A Go test that
  starts a simulator carries the `tfwsim` build tag. No test is written only to
  raise coverage.
- A published file names no private host, address, home path or account. Use
  RFC 5737 addresses, RFC 2606 names and relative issue links.

## Device rules

- CI touches no device. `make flash`, `make hw-test` and `make hw-enroll` are
  run by hand, on a bench.
- Record a board's factory state before the first write to it. Cortex-M:
  `make board-record`, without which `make flash` refuses.
- On Cortex-M, never run an option-byte, protection, lock, OTP or fuse
  operation.
- On a provisioned AVR part, never run a bare `avrdude -e` or a flash write
  without `-D`: the erase takes the device's identity. Use `make boot-flash`,
  which checks `EESAVE` first.
- AVR fuses and lock bits, and an ATECC608A's zone locks, can be irreversible.
  Read [fuses-and-lockbits.md](docs/security/fuses-and-lockbits.md) first.
- Provisioning commands are absent from every production image.
