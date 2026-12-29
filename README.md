# trusted-firmware

> **Status: REFERENCE** · Last verified: 2026-12-23

Generic microcontroller firmware and the Layer 0 Go SDK that drives it. It is
a drop-in replacement for basic Arduino firmware on any microcontroller and any
application: every Arduino capability — digital and analog I/O, PWM, tone, pulse
timing, EEPROM, I²C, SPI, 1-Wire — is reachable over a compact binary protocol
and from the Go SDK, and the firmware knows nothing about what is wired to it.

What basic Arduino firmware lacks, this adds: a secure bootloader (`tfw-boot`)
that measures and verifies the application, DICE device identity rooted in
hardware, and integration with go-trusted-platform so a platform can attest a
device, enforce policy on it and enroll it into a fleet. One ANSI C codebase,
small enough for the AVR-8 family and testable without hardware.

## Features

The firmware exposes primitives — GPIO, the pin scheduler, ADC, PWM, EEPROM,
I²C, SPI, 1-Wire — and decodes no sensors. A sensor protocol such as DHT22 is
decoded by the host, from timings the device captures. That is what makes one
image useful on any board: the device offers capability, the host supplies
meaning.

| | |
|---|---|
| Language | ANSI C (`-std=c11`), bare metal |
| Not used | The Arduino core, C++, and every Arduino library |
| Architectures | `ARCH` in each board's `profile.mk`: `avr` (`avr-gcc` + `avr-libc`), `cortex-m` (`arm-none-eabi-gcc`), `esp32` (ESP-IDF, `idf.py`) |
| Transport | A framed binary protocol, CRC-16 checked, over a UART, or over TCP through Ethernet (see below) |
| Host SDK | `sdk/go` — a Layer 0 Go module with **zero in-house dependencies** |
| Tested | host unit tests, the AVR firmware under simavr, the Cortex-M and ESP32 firmware under QEMU, and the Go SDK against `tfwsim` (the real firmware built for the host); no hardware required |

### Boards

Each board is a directory under `boards/` (`profile.mk`, `board_profile.h`,
`board.c`); `make firmware BOARD=<name>` builds it.

| Architecture | Boards |
|---|---|
| `avr` | `atmega328p` (the default), `atmega2560`, `atmega32u4`, `attiny85` |
| `cortex-m` | `nucleo-h563zi`, `stm32h573i-dk`, `frdm-mcxn947`, `nrf54l15-dk`, `rp2350-pico2w`, `frdm-imx95-m7` (Cortex-M7), `mps2-an505` and `mps2-an500` (QEMU models) |
| `esp32` | `esp32p4-poe`, `esp32-qemu` (QEMU model) |

### Transports

| Link | Build switch | Where |
|---|---|---|
| UART | the default (`src/proto/link_serial.c`) | every AVR and Cortex-M board |
| TCP through a WIZnet W5100 or W5500 | `ETH=1`, `ETH_CHIP` from the board profile (`src/net/`), `DHCP=1` for a lease | AVR boards whose profile names an `ETH_CHIP` |
| TCP through the SoC's own MAC, under lwIP | `ETH_MAC=1` (`hal_eth_netif.c`, `third_party/lwip`) | STM32H5 |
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

```sh
make docker-build      # the toolchain images: avr-gcc, arm-none-eabi-gcc, simavr, QEMU, Go, the linters; ESP-IDF
make docker-ci         # everything the gate requires
make docker-firmware   # build for BOARD (default atmega328p) in the toolchain image
make flash             # write it to a board on AVRDUDE_PORT
```

Only `flash` needs a board, and it runs on your machine: it calls the
board's flasher (`avrdude` on AVR) there, and builds the image there with
the host's toolchain when it is missing (`make firmware` is that host build).

```sh
make tfwsim             # the firmware, compiled for the host
make tfwsim-atecc608a   # the same with the ATECC608A driver: DICE evidence, no hardware
cd sdk/go && go run ./cmd/tfwctl <port> caps   # a serial port, tcp://host:port, or unix:<path>
```

## Documentation

- What the project builds, row by row: [docs/SPEC.md](docs/SPEC.md)
- The order the rows are built in: [ROADMAP.md](ROADMAP.md)
- Every feature's documents: [docs/README.md](docs/README.md)

## Development

The build, test and flash targets: [docs/development/building.md](docs/development/building.md).

### How it is tested without hardware

`tfwsim` is the firmware compiled for the host: the same `src/proto`, `src/core`
and `src/caps` the device runs, linked against a mock HAL, speaking the real
protocol on stdio or a pty. The Go SDK's tests talk to it. So the two codecs are
proven to agree before any board is involved — and the thing they are proven
against is the firmware itself rather than a hand-written fake that would drift
the moment either side changed.

Beyond that: the framer takes ten million random bytes under AddressSanitizer
and must never overrun, wedge or report a frame that was not there. The real
ATmega328P pin table is asserted against the datasheet on x86, because a wrong
port bit for pin 13 is otherwise findable only by wiring up a board and noticing
the wrong LED.

### Gates that are unusual, and why

- **`size-check`** fails the build when an image exceeds its board's budget. It
  is a prerequisite of `firmware`, not a report, so flash creep is caught on the
  commit that causes it.
- **`reproducible-check`** builds twice in different directories and fails if
  the images differ. The firmware hash is signed evidence, so a verifier needs a
  golden measurement computable from source; without this, an attestation
  verdict can never be better than "trust whatever hash the device reported".
- **`sdk-verify`** fails if `sdk/go` gains any in-house dependency. It is
  imported by projects above it in the stack, and a dependency pointing upward
  would make it unimportable by the very projects it exists for.
- **`verify-vectors`** holds the C and Go wire vectors to the same bytes. They
  are two files because neither language can include the other's, and two files
  that must agree eventually will not.

### Layout

```
Makefile, mk/    the build: CI runs the same targets a developer runs; mk/arch/ per architecture
include/tfw/     the contracts: status, protocol, config, HAL, board
src/proto/       CRC, framing, transport, the UART and Ethernet links
src/core/        bounded cursors, command dispatch
src/caps/        capability modules — one per command group
src/crypto/      the firmware's cryptography
src/net/         the WIZnet drivers, network configuration, DHCP
src/store/       persistent storage
src/tz/          the TrustZone secure side
src/hal/<arch>/  the firmware's HAL, the only firmware code that touches a register (avr, cortex-m, esp32; per-SoC directories under cortex-m)
boot/            tfw-boot, the bootloader; its own HAL in boot/hal/<arch>/
boards/          per-board descriptors: data, not code
sdk/go/          the host SDK, tfwctl and tfwprov
xkms/            the go-xkms device adapter (its own Go module)
optee/           the OP-TEE trusted application and vault
tools/           tfwsim (the firmware, built for the host), image-seal, suit-emit, platform-bake
test/            unit, integration, model, bench and hardware tests
testdata/        the wire vectors, shared with sdk/go
third_party/     vendored sources (lwIP)
docs/            the specification and every feature's documents
scripts/         the checks CI runs
docker/, build/  the toolchain images
```

## License

AGPL-3.0-or-later, or a commercial licence. See [LICENSE](LICENSE).
