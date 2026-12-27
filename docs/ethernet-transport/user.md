# Ethernet transport — user guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

The ATmega2560's default image is the Ethernet node (`ETH=1`, `CRYPTO=auto`,
W5100). The ATmega328P builds Ethernet on the element tier with `ETH=1`.

## What you need

- An Arduino Nano or Uno (ATmega328P) or an Arduino Mega 2560.
- A WIZnet W5100 shield (Arduino Ethernet Shield Rev3 or compatible) or a W5500
  shield (Arduino Ethernet Shield 2).
- The ATECC608C (MIKROE-6774 Click board) for the element tier: signed attestation, the alias
  certificate and enrolment. Without it, the Mega 2560 runs the software tier,
  which signs `ATTEST` evidence ES256 under a P-256 DeviceID derived from its
  UDS. The Mega's default `CRYPTO=auto` image also issues the alias certificate
  from that DeviceID and can enrol with it; a `CRYPTO=soft` image has no alias
  certificate and cannot enrol. The Nano and Uno have no software tier:
  `CRYPTO=soft` and `CRYPTO=auto`
  are refused on the 328P.
- A serial connection for provisioning and for writing the network settings.

The shield uses D10 for the controller's chip select, D4 for its SD card, and
the SPI pins (D11–D13 on the 328P, D50–D53 on the Mega). An Ethernet image
reserves those pins, so GPIO, PWM, the scheduler and `SPI_XFER` refuse them.
Tone is refused in an Ethernet image on both boards: its pin is D11, the SPI
data line, on the 328P and D10, the chip select, on the Mega.

## Build

```
make firmware BOARD=atmega2560
make firmware BOARD=atmega2560 ETH_CHIP=w5500
make firmware BOARD=atmega2560 CRYPTO=atecc608a ETH=1
make firmware BOARD=atmega328p ETH=1
make firmware BOARD=atmega328p ETH=1 ETH_CHIP=w5500
```

`ETH_CHIP` defaults to `w5100` and must match the shield. A mismatch is
detected at start and the Ethernet link stays down; serial still works.
`ETH=0` builds the Mega without Ethernet.

## Configure the network

The device's address and the endpoint it connects to are written once over
serial (step 6 of [onboarding](../device-onboarding/architecture.md)), from the
command line:

```
tfwctl <port> netcfg set --mac 02:00:00:00:00:01 --ip 192.0.2.10 \
    --mask 255.255.255.0 --gateway 192.0.2.1 --endpoint 192.0.2.20:7020
tfwctl <port> netcfg get
```

On an element-tier device the operator key is provisioned first, and
`netcfg set` takes `--serial <device serial hex> --operator-key <key.pem>` to
open the operator auth session it writes in; without them the device answers
`TFW_ERR_AUTH_REQUIRED` (17) and writes nothing
([network peer-binding ADR](adr-network-peer-binding.md)). The Nano and the Uno
are the exception: the ATmega328P's image does not link the operator auth
session (`TFW_FEATURE_AUTH_SESSION` is 0 in
`boards/atmega328p/board_profile.h`), so the device accepts `netcfg set` from
any host on its serial port, without the operator key. Leave out `--serial` and
`--operator-key` there.

`netcfg get` reads the block back. Every `netcfg set` flag but `--serial` and
`--operator-key` is required. A value tfwctl cannot parse is refused naming the
flag (`--mac: ...`). A missing value, or one the encoder cannot carry (an IPv6
address, a multicast MAC, a mask that is not contiguous), is refused by the
SDK's `*tfw.NetConfigError` naming the field. Nothing is written. On an image
built with `DHCP=1`, `--dhcp` takes the place of `--ip`, `--mask` and
`--gateway`, and the device leases them; `--dhcp` beside any of the three is
refused:

```
tfwctl <port> netcfg set --mac 02:00:00:00:00:01 --dhcp \
    --endpoint 192.0.2.20:7020
```

The same from Go, using `sdk/go`:

```go
err := dev.WriteNetConfig(ctx, tfw.NetConfig{
    MAC:      mac,
    IP:       netip.MustParseAddr("192.0.2.10"),
    Mask:     netip.MustParseAddr("255.255.255.0"),
    Gateway:  netip.MustParseAddr("192.0.2.1"),
    Endpoint: netip.MustParseAddrPort("192.0.2.20:7020"),
})
```

The device reads the block at each connection attempt, so it picks the
settings up within one retry interval (at most 64 s), with no reset. On a
network with no router, set `Gateway` to `0.0.0.0`.

The W5100 and W5500 have no built-in MAC address; the device uses whatever the
block holds. An Arduino shield carries its assigned address on a sticker: use
that when you have it. Otherwise use `tfw.DerivedMAC(id)`, a locally
administered unicast address derived from the device's identity, where `id` is
the DeviceID public key (64 bytes, X then Y) on the element tier and the
16-byte serial on the software tier. Writing the sticker address later
replaces the derived one.

## Accept the device

```go
l, err := tfw.Listen(":7020")
dev, err := l.Accept()
caps, err := dev.Caps(ctx)
```

Only `CAPS`, `APP_INFO`, `ATTEST`, `ATTEST_CERT`, `ATTEST_CSR`, the OTA
staging commands (`OTA_BEGIN`, `OTA_DATA`, `OTA_END`, `OTA_STATUS`) and the
signed OTA controls (`OTA_AUTH`, `OTA_ACTIVATE`, `OTA_CONFIRM`) are admitted
over Ethernet ([api.md](api.md)). On an image with the auth session (the
element tier, except the ATmega328P's), activate and confirm still need the operator session, which
opens only over serial, so they run over serial; over W5x00 Ethernet they
answer `TFW_ERR_AUTH_REQUIRED`. Every other command answers "unknown command";
use serial for those.

## If the device does not connect

- Check that the network block was written: read it back over serial with
  `tfwctl <port> netcfg get`.
- Check `ETH_CHIP` against the shield.
- The device retries on a backoff that grows from 1 s to 64 s. It never stops
  trying.
