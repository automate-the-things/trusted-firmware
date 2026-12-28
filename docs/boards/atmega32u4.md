# ATmega32U4

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> What the board in `boards/atmega32u4/` does not carry, and why. The normative contract
> is [`adding-a-board.md`](adding-a-board.md); the decisions themselves live in
> `boards/atmega32u4/board_profile.h`, where the build reads them.

The top 4 096 bytes of the 32U4's 32 768 hold Caterina, the USB CDC bootloader
a Leonardo ships with, so its budget is half of 28 672: 14 336 bytes of flash.
`make size-check` holds the image to `FLASH_BUDGET` in `profile.mk`. Flashing tfw-boot into that section replaces
Caterina, and with it the 1200-baud-touch reset the avr109 programmer depends
on: recovering the part then needs an ISP, not a USB cable
(`board_profile.h`).

## Attestation: the evidence frame only

| Command | On this board | Why |
|---|---|---|
| `ATTEST` 0x60 | yes | the evidence frame, with the measurement and the nonce |
| `ATTEST_CERT` 0x63 | **no** | `TFW_FEATURE_ALIAS_CERT 0`: the certificate builder, its template and the claims-set encoder are 2 540 bytes; an element-backed image with them measured 14 706, 370 over budget (`board_profile.h`) |
| `ATTEST_CSR` 0x64 | **no** | `TFW_FEATURE_ATTEST_CSR 0`; the build turns it on only beside `TFW_FEATURE_ALIAS_CERT` in any case (`include/tfw/config.h`) |

Both absences answer `TFW_ERR_UNKNOWN_CMD`, and `CAPS` reports feature bits 13
(`ALIAS_CERT`) and 15 (`ATTEST_CSR`) clear, so a host learns this before it
depends on either.

**What is lost.** A 32U4 cannot answer ACME `device-attest-01` (no alias
certificate) and cannot prove possession of its DeviceID key at ACME finalize
(no `ATTEST_CSR`), so it cannot be enrolled through that flow at all.
go-trusted-platform refuses it on the clear `CAPS` bits. `ATTEST` still works,
for runtime freshness.

**Why exclude rather than squeeze.** Enrolment here would need roughly
2.75–2.9 KB: the certificate builder plus the CSR. Dropping 1-Wire, the bus
commands and PWM together still falls short, and would break the promise that
every Arduino capability is on the wire. Raising the budget spends the half the
gate keeps in reserve on purpose. The alternatives, and the zero-byte custom
challenge rejected for every other board, are in
[`../dice-attestation/adr-possession-at-acme-finalize.md`](../dice-attestation/adr-possession-at-acme-finalize.md).
The profile turns `ATTEST_CSR` off by name, not only through `ALIAS_CERT`, so
the exclusion survives the certificate builder ever fitting.

## Tone: none

`TFW_FEATURE_TONE 0`: the tone driver runs on Timer2, and the 32U4 has no
Timer2. The tone commands answer `TFW_ERR_UNKNOWN_CMD`, and `CAPS` reports tone
absent.

## The Ethernet shield

`profile.mk` names `ETH_CHIP ?= w5100`, the Ethernet Shield Rev3's controller
(`ETH_CHIP=w5500` for Shield 2), so `ETH=1` links `src/net/` for this board.
`ETH` itself stays 0 by default. `board.c` flags the shield's lines
`TFW_PIN_ETH` so `CAPS` reports them taken in an Ethernet image: the W5x00
select on D10 (PB6), the SD socket's select on D4 (PD4) and the SPI lines on
pins 14 to 17 (MISO PB3, SCK PB1, MOSI PB2, SS PB0), the first three on the
ICSP header. `board_profile.h` holds the selects for tfw-boot (`TFW_ETH_CS_IO`,
`TFW_SD_CS_IO`). `profile.mk` sets no `BOARD_ROWS`, so no `ETH=1` image is a
matrix row.

`ETH=1` also turns on the OTA stager, which writes the external SPI NOR store
(`OTA_STORE := spi_nor`, its select on D8, PB4); `OTA_STAGE=0` leaves it out.
`OTA_MANIFEST=1` is refused on this board (`mk/firmware.mk`).
