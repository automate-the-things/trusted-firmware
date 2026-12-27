# Stack — Architecture

> **Status: REFERENCE** · Last verified: 2026-12-27
> Where trusted-firmware sits in the stack and how the projects above reach a device. The whole stack is drawn in go-trusted-platform's [Stack Architecture](https://github.com/automate-the-things/go-trusted-platform/blob/main/docs/unified-architecture.md).

trusted-firmware is a hardware root of the stack. The firmware runs on the device; the host side is `sdk/go`, a Layer 0 Go library with no in-house dependency, and `xkms`, an adapter module that makes a device a go-xkms key backend. A device is always remote to its host: the SDK reaches it over a serial link or Ethernet. The serial link is the device's UART; a host with only USB reaches it through a USB-to-serial bridge, because the firmware has no USB stack of its own.

```mermaid
flowchart TB
    tp["go-trusted-platform<br/>pkg/firmware/avr/attestation"]
    qb["go-quicbaas<br/>AVR key backend (quicbaasd)"]
    xk["go-xkms<br/>backend registry"]
    adapter["trusted-firmware/xkms<br/>backend type tfw"]
    sdk["trusted-firmware/sdk/go (Layer 0)<br/>wire protocol host side"]
    dev["Device firmware<br/>secure boot · DICE identity · wire protocol"]

    tp -->|"imports"| sdk
    qb -->|"imports"| sdk
    adapter -->|"RegisterExternalBackend"| xk
    adapter --> sdk
    sdk <-->|"UART, CRC-16 frames<br/>or Ethernet: the device dials the host over TCP"| dev
```

| Module | Consumed by | Mode |
|---|---|---|
| `sdk/go` | go-trusted-platform (AVR attestation), go-quicbaas (`cmd/quicbaasd` opens the serial port for the AVR key backend) | Embedded in the host process; talks to the device over the link |
| `xkms` | No program imports it yet; a program that supports the devices blank-imports it to register the `tfw` backend type (and its legacy name `avr`) in go-xkms | Embedded |
| Device firmware | Reached only through `sdk/go` | Remote device |

Targets beyond AVR (ESP32, ESP32-P4, STM32H5, nRF54L15, RP2350, MCXN947, the i.MX 95 Cortex-M7, and the QEMU MPS2 AN500 and AN505 machines) are in `boards/` ([multi-arch](../multi-arch/architecture.md)). Device applications live in their own `trusted-firmware-<application>` repositories.
