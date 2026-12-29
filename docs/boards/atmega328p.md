# ATmega328P (Arduino Nano)

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> A summary of what the board files in `boards/atmega328p/` say, with each value cited to where the
> build reads it. The normative contract is [`adding-a-board.md`](adding-a-board.md);
> where this page and a board file disagree, the board file is right and this
> page is the defect.

The primary target, and one of the two AVR boards that make AVR dev complete,
with the Mega ([`atmega2560.md`](atmega2560.md)): the Nano over Ethernet, with
the ATECC608C element. The same profile serves the Uno and the Pro Mini
(`board_profile.h`, top comment); A6 and A7 exist only on the Nano's TQFP
package.

## The part

| | Value | Source |
|---|---|---|
| Part | ATmega328P, avrdude part `m328p` | `boards/atmega328p/profile.mk` `MCU`, `AVRDUDE_PART` |
| Clock | 16 MHz | `profile.mk` `F_CPU` |
| Flash | 32 768 bytes | `profile.mk` `FLASH_TOTAL`; `board_profile.h` `TFW_FLASH_TOTAL` |
| SRAM | 2 048 bytes, last address `0x08FF` | `profile.mk` `RAM_TOTAL`, `RAM_END` |
| EEPROM | 1 024 bytes | `board_profile.h` `TFW_EEPROM_SIZE` |
| Flash budget | 28 672 bytes, the whole application region below tfw-boot | `profile.mk` `FLASH_BUDGET` |
| RAM budget | 1 024 bytes (half) | `profile.mk` `RAM_BUDGET` |
| Boot section | 4 096 bytes at `0x7000`, budget 4 096 | `profile.mk` `BOOT_SECTION`, `BOOT_BASE`, `BOOT_BUDGET`; `board_profile.h` `TFW_BOOT_REGION_SIZE`, `TFW_BOOT_REGION_BASE` |

The budgets are gates (`make size-check`), not estimates. The part facts are
those of Microchip's *ATmega328P* data sheet, DS40002061 (revision not
confirmed); the EESAVE fuse is high-fuse bit 3 (`BOOT_EESAVE_FUSE`,
`BOOT_EESAVE_BIT` in `profile.mk`, citing the data sheet's *Memory
Programming*, Fuse High Byte table; section number not confirmed). The Arduino
*Nano* documentation is <https://docs.arduino.cc/hardware/nano/> (SKU
A000005); no value on this page is cited to it.

### Build rows

The ATmega328P is supported only with a secure element. `make firmware-matrix`
builds and size-checks four rows:

| Row | Settings | Source |
|---|---|---|
| Element tier, serial (the default) | `CRYPTO=atecc608a` | `BOARD_TIERS`, `CRYPTO ?=` in `profile.mk` |
| Element tier, Ethernet Shield Rev3 | `CRYPTO=atecc608a ETH=1` | `BOARD_ROWS` |
| Element tier, Ethernet Shield 2 | `CRYPTO=atecc608a ETH=1 ETH_CHIP=w5500` | `BOARD_ROWS` |
| The provisioning image, never a production one | `CRYPTO=atecc608a PROVISION=1` | `BOARD_ROWS` |

`CRYPTO=soft` and `CRYPTO=auto` are refused at parse time, before anything
builds: `BOARD_REFUSED_TIERS := soft auto` in the profile, and the
`$(error ...)` in `mk/firmware.mk` that reads it. `scripts/test_board_rows.py`
(`make scripts-test`) holds the board to that, and to the four rows.

With no element answering at init the image still runs: `CAPS` reports no
crypto tier and `ATTEST` answers `TFW_ERR_NOT_PROVISIONED`
(`src/crypto/atecc608a/provider.c`; `test/unit/test_atecc.c`, the tfwctl E2E
`TestE2EElementImageWithNoElementRunsAndIsNotProvisioned`, and the simavr
harness, which runs this image with nothing on the TWI).

One thing is off on this board: the operator-signature auth session
(`AUTH_CHALLENGE`/`AUTH_RESPONSE`), `TFW_FEATURE_AUTH_SESSION 0` in
`board_profile.h`. It answers `TFW_ERR_UNKNOWN_CMD` with its `CAPS` bit clear.

The element image carries `ATTEST_CSR`, the possession signature ACME finalize
needs, beside the alias certificate whose template it reads, and sets `CAPS`
bit 15 (`test_the_element_image_carries_the_alias_certificate_and_attest_csr`
in `test/unit/test_board_328p.c`). No Nano has yet run `ATTEST_CSR` or enrolled
on hardware.

## Board id

`0x01` (`TFW_BOARD_ID`), in the AVR range of the
[board-id registry](board-id-registry.md). The SUIT class id is
UUIDv5 `7a83e13f-8c4f-51bb-80ab-e1b82735410e` (`TFW_SUIT_CLASS_ID`).

## Pins in summary

All names below are in `boards/atmega328p/board_profile.h` unless the source
says `board.c`.

| | Value | Source |
|---|---|---|
| Pins | 22: D0–D13 are 0–13, A0–A5 are 14–19, A6/A7 are 20/21 | `TFW_PIN_COUNT` |
| Ports | 3: B=0, C=1, D=2 | `TFW_PORT_COUNT`; `board.c` `tfw_board_ports` |
| PWM | 4 units: pins 3, 9, 10, 11 | `TFW_PWM_COUNT`; `board.c` `tfw_board_pwms` |
| ADC | 8 channels; A6/A7 ADC-only, `TFW_PORT_NONE` | `TFW_ADC_COUNT`; `board.c` pins 20, 21 |
| Tick | Timer0; pins 5 and 6 are `TFW_PWM_RSVD` | `TFW_TICK_TIMER`; `board.c` pins 5, 6 |
| Tone | Timer2, pin 11 (OC2A = PB3) | `TFW_TONE_TIMER`, `TFW_TONE_PIN` |
| Serial | the one USART on pins 0/1 (PD0/PD1), marked `TFW_PIN_IN_USE` | `TFW_UART_N`; `board.c` pins 0, 1 |
| LED | pin 13, PB5 | `board.c` pin 13 |
| Scheduler | 8 slots | `TFW_SCHED_SLOTS` |

`test/unit/test_board_328p.c` holds the table to these facts under
`make board-sweep`.

## The Ethernet shield and the element

The pins are stated in `board_profile.h`; `board.c` flags the shield's pins
`TFW_PIN_ETH` so `CAPS` reports them taken.

| Line | Pin | Port | Source |
|---|---|---|---|
| WIZnet chip select | D10 | PB2 | `TFW_ETH_CS_IO`; `board.c` pin 10 |
| SD socket select (held high) | D4 | PD4 | `TFW_SD_CS_IO`; `board.c` pin 4 |
| SPI MOSI / MISO / SCK | D11 / D12 / D13 | PB3 / PB4 / PB5 | `TFW_SPI_BIT_MOSI`, `TFW_SPI_BIT_SCK`; `board.c` pins 11–13 |
| OTA store chip select (ADR open question 2, decided) | D8 | PB0 | `TFW_OTA_STORE_CS_PIN`, `TFW_OTA_STORE_CS_IO`; `board.c` pin 8 |
| Element SDA / SCL | A4 / A5 | PC4 / PC5 | `TFW_ELEMENT_PIN_SDA`, `TFW_ELEMENT_PIN_SCL`; `board.c` pins 18, 19 |

Pin 13 carries both the LED and SCK, and pin 11 both MOSI and the tone
output. The controller is the Ethernet Shield Rev3's W5100 unless the build
says `ETH_CHIP=w5500` (`ETH_CHIP ?= w5100` in `profile.mk`); see
[`../ethernet-transport/`](../ethernet-transport/architecture.md). The element
is the ATECC608C on the MIKROE-6774 Click, TrustFLEX at `0x36`, 100 kHz
(`TFW_ELEMENT_I2C_ADDR`, `TFW_ELEMENT_I2C_HZ`); the profile cites the Click
schematic and Microchip DS40002515B for both. The board test holds the
element to the TWI pins and clear of the shield
(`test_the_click_element_is_on_the_twi_pins_at_0x36`,
`test_the_click_element_does_not_collide_with_the_ethernet_shield`).

## Boot section and boot rows

tfw-boot occupies the top 4 KB, and the application region is everything below
it (`TFW_APP_REGION_SIZE` is `TFW_BOOT_REGION_BASE`). There is one internal
slot: OTA stages into the external SPI NOR store (`OTA_STORE := spi_nor`;
`TFW_OTA_STORE_*`). There is no boot-time rollback on this part: the
application keeps no backup in the store's `PREV` area (`OTA_NO_PREV := 1`,
which links `ota_prev_none.c`), and tfw-boot does not restore from it
(`BOOT_PREV ?= 0`).

The row that ships is `atmega328p:atecc608a:atecc608a:atecc608a:0:0` in
`BOOT_SUPPORTED` in `mk/boot.mk`: the element tier, no boot-side OTA session
and no store driver in the bootloader. The measured sizes and margin are in
[`../secure-boot/cli.md`](../secure-boot/cli.md) and
[`../ota/`](../ota/architecture.md#atmega32u4-store-row-unsupported-candidate-and-the-atmega328p);
this page does not copy them.

## EEPROM regions

- The platform block, `0x000`–`0x0BF`:
  [`../secure-boot/api.md`](../secure-boot/api.md#reserved-eeprom).
- The network block, 32 bytes at `0x140` (`TFW_NETCFG_ADDR`):
  [`../ethernet-transport/api.md`](../ethernet-transport/api.md).

## Flashing on the bench

The application goes in over Optiboot, avrdude programmer `arduino` at 115200
(`AVRDUDE_PROG`, `AVRDUDE_BAUD` in `profile.mk`). The bench Nano has no serial
bootloader that answers ([its factory record](../development/bench/nano.md)),
so Optiboot goes in by ISP first, with the fuses and the steps in
[`../development/isp-route.md`](../development/isp-route.md#the-nano-next).
tfw-boot goes in only by ISP as well, and `make boot-flash` reads EESAVE before
any erase (`BOOT_EESAVE_FUSE`, `BOOT_EESAVE_BIT`;
[`../development/flashing.md`](../development/flashing.md#re-provisioning-a-board-over-isp)).
The Nano must come off its Ethernet base while the programmer holds it in
reset, because D10 floats ([`isp-route.md`](../development/isp-route.md#the-nano-next), step 2).
