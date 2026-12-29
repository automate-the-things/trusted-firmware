# Cortex-M — user guide

> **Status: NORMATIVE** · Scope: trusted-firmware, Cortex-M port (#161) · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

This guide covers the two emulated Cortex-M boards: Arm's AN505 (a
Cortex-M33) and AN500 (a Cortex-M7) in QEMU. The silicon boards have their
own pages under [`../boards/`](../boards/).

## What you need

- The Arm toolchain and QEMU, as Debian packages: `gcc-arm-none-eabi`,
  `binutils-arm-none-eabi`, `libnewlib-arm-none-eabi` and `qemu-system-arm`.
  The devcontainer and the CI image have them. Without them a Cortex-M build
  stops and names the missing tool; nothing is skipped.
- A host C compiler and Go, for the signer, the wire checker and the tfwctl
  suite the tests build; `python3` for the wire suite's QMP helpers.

## Build

```
make firmware   BOARD=mps2-an505 CRYPTO=soft
make bootloader BOARD=mps2-an505 BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 BOOT_STORE=0
```

The first builds the application, the second tfw-boot; `BOARD=mps2-an500`
builds the Cortex-M7's. `soft` is the only crypto tier run in QEMU (mps2-an505 also
size-checks an `atecc608a:I2C=1` and an `optiga:I2C=1` row), and every
tfw-boot row verifies a P-256 signature in software. The rows differ in OTA in
boot, the image store and two slots ([architecture.md](architecture.md#what-tfw-boot-verifies));
any other configuration is refused before anything is built.

| Row | Application | tfw-boot |
|---|---|---|
| base | as above | as above |
| OTA in boot, mps2-an505 only; built, not run in QEMU | as above | `BOOT_OTA=1` |
| store | `OTA_STAGE=1` | `BOOT_STORE=1` |
| two slots | `OTA_STAGE=1 BOOT_AB=1` | `BOOT_STORE=1 BOOT_AB=1` |
| a bus or pin feature | one of `SPI=1`, `I2C=1`, `PWM=1`, `TONE=1`, `PULSE=1`, `ONEWIRE=1` | the base row's |

Each row's application builds in a directory of its own, for example
`build/mps2-an505/soft-stage-ab` or `build/mps2-an500/soft-spi`; `make firmware-dir`
prints it.

The images are not usable as built: tfw-boot's key and device secret slots are
empty and the application is unsigned. The tests below provision and sign
them.

## Run the emulation tests

```
make integration-test-cortex-m
make integration-test-cortex-m-wire
make integration-test-cortex-m-tz
```

None needs a `BOARD`. The first two run mps2-an505 and then mps2-an500, and
`integration-test-cortex-m-<board>` or `integration-test-cortex-m-wire-<board>`
runs one board. The third runs the TrustZone-M split (`TZ=1`) on mps2-an505: the
secure image enters the non-secure one, and a non-secure read of secure SRAM is
a SecureFault (`test/integration/cortex-m/qemu_tz_test.sh`). The first ends with
the third, after it builds the split for the NUCLEO-H563ZI
(`make tz-firmware BOARD=nucleo-h563zi`), which no emulator runs.

`integration-test-cortex-m` builds the base row, provisions tfw-boot with a
fresh P-256 key and a fresh device secret, signs the application, and boots
four QEMU machines, each with the console on a local socket
(`test/integration/cortex-m/qemu_test.sh`):

| Run | Image | Passes when |
|---|---|---|
| genuine | signed with the provisioned key | it answers `CAPS` with the board's id and tier 1, takes a soft reset, is verified again and answers again |
| tampered | one bit flipped after signing | it stays silent for the whole window (10 s) and QEMU is still running |
| otherkey | signed with a key tfw-boot does not hold | the same |
| unprovisioned | the genuine image, no platform block loaded | it answers no `PING`, its EVENT names `TFW_ERR_NOT_PROVISIONED`, and QEMU is still running (#542) |

On mps2-an505, whose image links the tamper-response engine (`HSM := 1` in its
`profile.mk`), the run also boots one machine per case
`noset`, `forged`, `replay`, `silence`, `reported` and `noverdict`, each on a fresh
image and each driven by `wirecheck -hsm`
(`test/integration/cortex-m/qemu_test.sh`).

`integration-test-cortex-m-wire` boots the same signed image with its UART on
a pty and runs the tfwctl wire suite (`make hw-test`) against it, resetting
the guest through QMP where a board's DTR line would
(`test/integration/cortex-m/qemu_wire_test.sh`). It also boots the image for
the reset-cause and fault rows (and, on mps2-an500, the MPU rows), then runs
the store, two-slot, SPI, I2C, tone, pulse, 1-Wire and PWM rows, and on mps2-an505 the
row for version 3 of the claims set.
[engineering.md](engineering.md#the-suite-rows-per-board) lists every row's tests per
board.

What they prove: the core, tfw-boot's verification, OTA through the store and
two slots, and the wire protocol run on two 32-bit Arm cores; a reset goes
back through tfw-boot; and tfw-boot refuses an image that is altered or signed
by the wrong key. What they do not prove: anything about a vendor SoC, real
flash, or a physical board.

Two environment variables change `qemu_test.sh`'s windows: `CM_SILENT`
(default `10s`), how long a refused image must stay silent, and `CM_WAIT`
(default `60s`), how long the genuine image has to answer.

## Troubleshooting

| You see | Cause |
|---|---|
| `arm-none-eabi-gcc is not on PATH` | the toolchain packages are missing |
| `qemu-system-arm is not on PATH` | install `qemu-system-arm` |
| `python3 is not on PATH` | the wire suite reads the pty's path over QMP with Python |
| `... is ARCH avr; run make integration-test-cortex-m` | `cortex-m-qemu-image` was reached with a non-Cortex-M board; call the test target instead |
| `qemu_test: genuine: the signed image did not answer` | tfw-boot refused the genuine image, or the application did not start; the QEMU log's last lines follow the message |
| `qemu_test: tampered: tfw-boot booted an image it must refuse` | a verification failure: treat it as a security defect |
| `QEMU exited: the guest crashed it rather than halting` | the guest faulted QEMU itself; a refusal halts, it never exits |
| `make flash` exits 1 | the board is emulated: QEMU loads the image |

Each run's QEMU log is beside the images, in the board's integration build
directory, as `<run>.qemu.log` (`wire-<run>.qemu.log` for the wire suite).
