# trusted-firmware

> **Status: REFERENCE** · Last verified: 2026-12-27

Generic microcontroller firmware in ANSI C, and the Layer 0 Go SDK that drives
it. It is for people who build devices on a microcontroller and want what basic
Arduino firmware does, digital and analog I/O, PWM, tone, pulse timing, EEPROM,
I²C, SPI and 1-Wire, over a compact binary protocol, together with what that
firmware lacks: a secure bootloader (`tfw-boot`) that measures and verifies the
application, a DICE device identity, and evidence that lets
go-trusted-platform attest a device and enroll it into a fleet.

## Status

The project has only alpha tags. Any public surface may change until the
version 1 release candidate
([what is public](docs/public-surface-stability/engineering.md)).

- **Works today:** the wire protocol, the device capabilities, secure boot,
  DICE evidence, provisioning, the Go SDK and the application interface. CI
  tests them with no hardware: the AVR images under simavr, and the SDK against
  the firmware built for the host.
- **Does not work yet:** no real board has a recorded enrollment run
  ([#7](../../issues/7)). The Cortex-M, ESP32 and OP-TEE ports are in
  progress; CI builds them and runs their emulated targets under QEMU, and
  several boards have never run their image. The SE05x element tier is not
  started.

[docs/SPEC.md](docs/SPEC.md) says what is done and what is left, row by row.

## Features

The firmware offers primitives and decodes no sensors. The host decodes a
sensor protocol such as DHT22 from the timings the device captures, so one
image is useful on any board.

One line for each feature row of [docs/SPEC.md](docs/SPEC.md):

| Feature | Status | What it is |
|---|---|---|
| [wire-protocol](docs/wire-protocol/architecture.md) | shipped | The framed, CRC-16 checked binary protocol, the same over a UART and TCP |
| [device-capabilities](docs/device-capabilities/architecture.md) | shipped | GPIO, the pin scheduler, analog read, PWM, tone, pulse, EEPROM, I²C, SPI and 1-Wire as commands |
| [boards](docs/boards/) | shipped | A board is data: a profile, pin tables and build budgets |
| [dice-attestation](docs/dice-attestation/architecture.md) | shipped | The device's DICE identity, alias certificate and signed evidence |
| [secure-boot](docs/secure-boot/architecture.md) | shipped | `tfw-boot` measures and verifies the application on every reset and refuses a rollback |
| [device-provisioning](docs/device-provisioning/architecture.md) | shipped | Takes a blank part to a device with an identity, once, on a bench |
| [host-sdk](docs/host-sdk/architecture.md) | shipped | The Go SDK, `tfwctl`, `tfwprov` and the host-built firmware `tfwsim` |
| [xkms-adapter](docs/xkms-adapter/architecture.md) | in progress | The device as a read-only go-xkms key provider |
| [ethernet-transport](docs/ethernet-transport/architecture.md) | in progress | The wire protocol over TCP through a WIZnet W5100 or W5500 |
| [cortex-m](docs/cortex-m/architecture.md) | in progress | The Cortex-M port, Cortex-M7 and Cortex-M33 first |
| [stm32h5](docs/multi-arch/adr-stm32h573i-dk-onboarding.md) | in progress | The STM32H5 boards, with TF-M as the secure world |
| [secure-element-se05x](docs/development/bench/se052f.md) | future | An element tier on the NXP EdgeLock SE052F |
| [optiga-trust-m](docs/multi-arch/adr-optiga-trust-m-onboarding.md) | in progress | An element tier on the Infineon OPTIGA Trust M V3 |
| [rp2350](docs/multi-arch/adr-rp2350-pico2w-onboarding.md) | in progress | The Raspberry Pi Pico 2 W |
| [nrf54l15](docs/boards/nrf54l15-dk.md) | in progress | The nRF54L15-DK; on hold |
| [mcxn947](docs/boards/frdm-mcxn947.md) | in progress | The FRDM-MCXN947, with its identity in the EdgeLock secure subsystem |
| [optee-trustzone](docs/optee-trustzone/architecture.md) | in progress | The OP-TEE trusted application on Arm TrustZone-A |
| [optee-vault-ta](docs/optee-trustzone/architecture.md) | in progress | An OP-TEE trusted application that keeps bytes in secure-world RAM behind a handle |
| [esp32](docs/esp32/engineering.md) | in progress | The ESP-IDF port for the ESP32 parts |
| [esp32-p4](docs/esp32-p4/engineering.md) | in progress | The ESP32-P4 over Ethernet, with its identity keyed from an eFuse secret |
| [imx95](docs/imx95/architecture.md) | in progress | The firmware on the i.MX 95's Cortex-M7 |
| [hsm-self-defence](docs/hsm-self-defence/architecture.md) | in progress | The i.MX 95 M7's tamper response under a policy the tenant signs |
| [device-security-event-evidence](docs/xkms-adapter/engineering.md#requirements-device-security-event-evidence) | shipped | The digest of the device's security-event record inside its signed evidence |
| [manifest-device-layers](docs/manifest-device-layers/engineering.md) | in progress | Evidence that names each measured layer and the type of its root |
| [application-sdk](docs/application-sdk/architecture.md) | shipped | The interface an application in its own repository links against |
| [ota](docs/ota/architecture.md) | in progress | Signed updates with a trial boot, confirm and rollback |
| [device-onboarding](docs/device-onboarding/architecture.md) | in progress | This project's side of enrolling a device that has no TPM |
| [public-surface-stability](docs/public-surface-stability/engineering.md) | shipped | Every public surface, its version and the check that guards it |
| [docs-match-main](docs/README.md) | shipped | The documents describe what main does |
| [maintenance](../../issues/1045) | in progress | Dependency updates and CI configuration |
| [sbom](../../issues/1675) | planned | A signed CycloneDX SBOM for every released artifact |

### Boards

Each board is a directory under `boards/` (`profile.mk`, `board_profile.h`,
`board.c`); `make firmware BOARD=<name>` builds it. The firmware is bare metal
C (`-std=c11`), with no Arduino core, C++ or Arduino library.

| Architecture | Toolchain | Boards |
|---|---|---|
| `avr` | `avr-gcc`, `avr-libc` | `atmega328p` (the default), `atmega2560`, `atmega32u4`, `attiny85` |
| `cortex-m` | `arm-none-eabi-gcc` | `nucleo-h563zi`, `stm32h573i-dk`, `frdm-mcxn947`, `nrf54l15-dk`, `rp2350-pico2w`, `frdm-imx95-m7` (Cortex-M7), `mps2-an505` and `mps2-an500` (QEMU models) |
| `esp32` | ESP-IDF, `idf.py` | `esp32p4-poe`, `esp32-qemu` (QEMU model) |

### Transports

| Link | Build switch | Where |
|---|---|---|
| UART | the default (`src/proto/link_serial.c`) | every AVR and Cortex-M board |
| TCP through a WIZnet W5100 or W5500 | `ETH=1`, `ETH_CHIP` from the board profile (`src/net/`), `DHCP=1` for a lease | AVR boards whose profile names an `ETH_CHIP` |
| TCP through the SoC's own MAC, under lwIP | `ETH_MAC=1` (`src/hal/cortex-m/stm32h5/hal_eth_netif.c`, `third_party/lwip`) | STM32H5 |
| TCP through the SoC's MAC under ESP-IDF `esp_eth` (`src/hal/esp32/hal_eth.c`, `hal_uart.c`) | always: the board's `sdkconfig.defaults` selects the EMAC or QEMU's OpenCores MAC | every ESP32 board, which has no UART link |

`tfwctl` takes a serial port, `tcp://host:port` for an Ethernet device, or
`unix:<path>` for an emulator's UART on a Unix socket.

## Install

The host SDK and its commands are Go modules:

```sh
go get github.com/jeremyhahn/trusted-firmware/sdk/go
go install github.com/jeremyhahn/trusted-firmware/sdk/go/cmd/tfwctl@latest
go install github.com/jeremyhahn/trusted-firmware/sdk/go/cmd/tfwprov@latest
```

The firmware is built from this repository; Docker supplies every toolchain.

## Quick start

With no hardware, run the firmware on the host and talk to it:

```sh
make tfwsim             # the firmware, compiled for the host
make tfwsim-atecc608a   # the same with the ATECC608A driver: DICE evidence, no hardware
cd sdk/go && go run ./cmd/tfwctl <port> caps   # a serial port, tcp://host:port, or unix:<path>
```

[docs/host-sdk/user.md](docs/host-sdk/user.md) starts the simulator and gives
its port. For a board:

```sh
make docker-build      # the toolchain images: avr-gcc, arm-none-eabi-gcc, simavr, QEMU, Go, the linters; ESP-IDF
make docker-firmware   # build for BOARD (default atmega328p) in the toolchain image
make flash             # write it to a board on AVRDUDE_PORT
```

Only `flash` needs a board, and it runs on your machine: it calls the
board's flasher (`avrdude` on AVR) there, and builds the image there with
the host's toolchain when it is missing (`make firmware` is that host build).
Read [docs/development/flashing.md](docs/development/flashing.md) first.

## Configuration

The inputs are `make` variables, set on the command line:

| Input | Default | What it sets |
|---|---|---|
| `BOARD` | `atmega328p` | The board: a directory under `boards/` |
| `CRYPTO` | the board's profile, else `soft` | The crypto tier; the board's `BOARD_TIERS` lists what it builds |
| `ETH` | `0`; `1` on `atmega2560` | `1` links the WIZnet Ethernet transport |
| `ETH_CHIP` | the board's profile, `w5100` | The WIZnet controller: `w5100` or `w5500` |
| `DHCP` | `0` | `1` links the DHCP client; needs `ETH=1` |
| `ETH_MAC` | `0` | `1` links the STM32H5's own Ethernet MAC |
| `APP_DIR` | empty | The application to link ([application SDK](docs/application-sdk/user.md)) |
| `AVRDUDE_PORT` | the board's profile | The port `make flash` writes an AVR board on |
| `CM_PROBE_SERIAL` | empty | The debug probe of a Cortex-M board |
| `MODULE_ENV_FILE` | empty | The file of forge credentials `make docker-build` fetches the private Go modules with |

The bootloader's switches are in
[docs/secure-boot/cli.md](docs/secure-boot/cli.md), and a device's network
settings in [docs/ethernet-transport/cli.md](docs/ethernet-transport/cli.md).

## Documentation

- What the project builds, row by row: [docs/SPEC.md](docs/SPEC.md)
- The order the rows are built in: [ROADMAP.md](ROADMAP.md)
- Where the device sits below go-xkms, go-quicbaas and go-trusted-platform:
  [docs/stack/architecture.md](docs/stack/architecture.md)
- Every feature's documents: [docs/README.md](docs/README.md)

## Development

```sh
make docker-build   # the toolchain images
make docker-ci      # build, test, integration test and security checks: what CI requires
make host-test      # the unit tests alone
make help           # every target
```

- The build, the source layout and adding a board:
  [docs/development/building.md](docs/development/building.md)
- What each test tier and gate catches, and why:
  [docs/development/testing.md](docs/development/testing.md)

## License

AGPL-3.0-or-later, or a commercial licence. See [LICENSE](LICENSE).
