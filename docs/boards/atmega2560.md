# ATmega2560 (Arduino Mega 2560)

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> A summary of what the board files in `boards/atmega2560/` say, with each value cited to where the
> build reads it. The normative contract is [`adding-a-board.md`](adding-a-board.md);
> where this page and a board file disagree, the board file is right and this
> page is the defect.

One of the two AVR boards that make AVR dev complete, with the Nano
([`atmega328p.md`](atmega328p.md)): the Mega over Ethernet, with the ATECC608C
element. It is the only AVR board with A/B slots. Its element image carries
`ATTEST_CSR`, as the Nano's does.

## The part

| | Value | Source |
|---|---|---|
| Part | ATmega2560, avrdude part `m2560` | `boards/atmega2560/profile.mk` `MCU`, `AVRDUDE_PART` |
| Clock | 16 MHz | `profile.mk` `F_CPU` |
| Flash | 262 144 bytes | `profile.mk` `FLASH_TOTAL`; `board_profile.h` `TFW_FLASH_TOTAL` |
| SRAM | 8 192 bytes, last address `0x21FF` | `profile.mk` `RAM_TOTAL`, `RAM_END` |
| EEPROM | 4 096 bytes, asserted against avr-libc's `E2END` | `board_profile.h` `TFW_EEPROM_SIZE` |
| Flash budget | 65 536 bytes (a quarter of the part) | `profile.mk` `FLASH_BUDGET`; `board_profile.h` `TFW_FLASH_BUDGET` |
| RAM budget | 2 048 bytes (a quarter) | `profile.mk` `RAM_BUDGET`; `board_profile.h` `TFW_RAM_BUDGET` |
| Boot section | 8 192 bytes at `0x3E000`, budget 8 192 | `profile.mk` `BOOT_SECTION`, `BOOT_BASE`, `BOOT_BUDGET`; `board_profile.h` `TFW_BOOT_REGION_SIZE`, `TFW_BOOT_REGION_BASE` |

The budgets are gates (`make size-check`), not estimates; why the
fractions are what they are, and why the RAM gate is 2 048, is in the comment
above `TFW_FLASH_TOTAL` in `board_profile.h`. The part facts agree
with Microchip's *ATmega640/V-1280/V-1281/V-2560/V-2561/V* data sheet,
DS40002211A (features page: 256 KB flash, 8 KB SRAM, 4 KB EEPROM), and the
Arduino *Mega 2560 Rev3* documentation (SKU A000067: 16 MHz, 4 KB EEPROM,
<https://docs.arduino.cc/hardware/mega-2560/>). The EESAVE fuse is high-fuse
bit 3 (`BOOT_EESAVE_FUSE`, `BOOT_EESAVE_BIT` in `profile.mk`, citing the data sheet's *Memory Programming*, Fuse
High Byte table; section number not confirmed).

### Build rows

`ETH=1` is this board's default (`ETH ?= 1` in `profile.mk`): `make firmware BOARD=atmega2560` with no `ETH=` builds the Ethernet image,
with the OTA stager. The default tier is `CRYPTO=auto` (`CRYPTO ?= auto`): one image that runs the element when one
answers at init, else the soft DICE root. The shieldless bench Mega is a named
row of its own, `ETH=0`, on every tier (`BOARD_ROWS`).
`make firmware-matrix` builds and size-checks ten: the six below, plus the two
OPTIGA Trust M measurement rows (`CRYPTO=optiga`, `ETH=1` and `ETH=0`), the
DHCP measurement (`CRYPTO=auto ETH=1 DHCP=1`) and the provisioning image
(`CRYPTO=atecc608a PROVISION=1`), which is never a production one (`BOARD_TIERS`
and `BOARD_ROWS`). The
measurement rows are not a tier; the six are:

| Row | Settings |
|---|---|
| The runtime tier, Ethernet (the default) | `CRYPTO=auto` (`ETH=1`) |
| Software tier, Ethernet | `CRYPTO=soft` (`ETH=1`) |
| Element tier, Ethernet | `CRYPTO=atecc608a` (`ETH=1`) |
| The runtime tier, the shieldless bench Mega | `CRYPTO=auto ETH=0` |
| Software tier, the shieldless bench Mega | `CRYPTO=soft ETH=0` |
| Element tier, the shieldless bench Mega | `CRYPTO=atecc608a ETH=0` |

The boot harness's serial legs and `make bench-check` name `ETH=0`
(`mk/boot.mk`, `mk/bench.mk`). The ATECC608C is never required: with no element
on the bus the default image runs the soft DICE root, and its evidence names that
root by its algorithm, HMAC-SHA256, where the element's is ES256 (the `tfwctl`
E2E `TestE2EAutoWithNoElementAttestsOnTheSoftRoot`). The soft root's identity
is the CDI a soft tfw-boot derives from the UDS in boot-section flash under the
lock bits; behind the stock bootloader the image runs but `ATTEST` answers "no
provisioned identity".

The element tier over Ethernet measured 1 027 bytes of RAM (`.bss` 946,
`.noinit` 1, the handoff block 80). The RAM gate is 2 048 bytes, a quarter of
SRAM like the flash budget. The rest of the 8 KB is stack.

## Board id

`0x02` (`TFW_BOARD_ID`), in the AVR range of the
[board-id registry](board-id-registry.md). The SUIT class id is
UUIDv5 `dc97b9d0-38d6-58e0-bb18-98bb2414d131` (`TFW_SUIT_CLASS_ID`).

## Pins in summary

All names below are in `boards/atmega2560/board_profile.h` unless the source
says `board.c`.

| | Value | Source |
|---|---|---|
| Pins | 70: D0–D53 are 0–53, A0–A15 are 54–69 | `TFW_PIN_COUNT` |
| Ports | 11, A=0 … L=10, no port I; H–L in extended I/O at `0x100`+ | `TFW_PORT_COUNT`, `TFW_ADDR_PINA`…`TFW_ADDR_PINL`; `board.c` `tfw_board_ports` |
| PWM | 13 units on Timers 1–5 | `TFW_PWM_COUNT`; `board.c` `tfw_board_pwms` |
| ADC | 16 channels, A0–A7 on port F, A8–A15 on port K | `TFW_ADC_COUNT`; `board.c` pins 54–69 |
| Tick | Timer0; pins 4 (PG5) and 13 (PB7) are `TFW_PWM_RSVD` | `TFW_TICK_TIMER`; `board.c` pins 4, 13 |
| Tone | Timer2, pin 10 (OC2A = PB4, not pin 11) | `TFW_TONE_TIMER`, `TFW_TONE_PIN` |
| Serial | USART0 on pins 0/1 (PE0/PE1), marked `TFW_PIN_IN_USE` | `TFW_UART_N`, `TFW_UART_RX_VECT`; `board.c` pins 0, 1 |
| LED | pin 13, PB7 | `board.c` pin 13 |
| Scheduler | 16 slots | `TFW_SCHED_SLOTS` |

Arduino's page counts 15 PWM pins; the descriptor offers 13 because Timer0's
two belong to the tick. Pins 30–37 and 42–49 count *down* their ports
(`board.c`). Every pin has a digital port; none is ADC-only.
`test/unit/test_board_2560.c` holds the table to these facts under
`make board-sweep`.

## The Ethernet shield and the element

The pins are stated in `board_profile.h`; `board.c` flags the shield's pins
`TFW_PIN_ETH` so `CAPS` reports them taken.

| Line | Pin | Port | Source |
|---|---|---|---|
| WIZnet chip select | D10 | PB4 | `TFW_ETH_CS_IO`; `board.c` pin 10 |
| SD socket select (held high) | D4 | PG5 | `TFW_SD_CS_IO`; `board.c` pin 4 |
| SPI MISO / MOSI / SCK / SS | D50 / D51 / D52 / D53 | PB3 / PB2 / PB1 / PB0 | `TFW_SPI_BIT_MOSI`, `_SCK`, `_SS`; `board.c` pins 50–53 |
| OTA store chip select (ADR open question 2, decided) | D8 | PH5 | `TFW_OTA_STORE_CS_PIN`, `TFW_OTA_STORE_CS_IO`; `board.c` pin 8 |
| Element SDA / SCL | D20 / D21 | PD1 / PD0 | `TFW_ELEMENT_PIN_SDA`, `TFW_ELEMENT_PIN_SCL`; `board.c` pins 20, 21 |

The controller is the Ethernet Shield Rev3's W5100 unless the build says
`ETH_CHIP=w5500` (`ETH_CHIP ?= w5100` in `profile.mk`); see
[`../ethernet-transport/`](../ethernet-transport/architecture.md). The element
is the ATECC608C on the MIKROE-6774 Click, TrustFLEX at `0x36`, 100 kHz
(`TFW_ELEMENT_I2C_ADDR`, `TFW_ELEMENT_I2C_HZ`). The Mega's A4/A5 are not the
TWI pins, so a Click wired as on a Nano is not on the bus. The board test holds
the element to the TWI pins and clear of the shield
(`test_the_click_element_is_on_the_twi_pins_at_0x36`,
`test_the_click_element_does_not_collide_with_the_ethernet_shield` in
`test/unit/test_board_2560.c`).

## Boot section and boot rows

tfw-boot occupies the top 8 KB (`TFW_BOOT_REGION_BASE`). The application
region is the A/B primary slot, 64 KB at `0x00000`; the secondary slot follows
at `0x10100` (`TFW_SWAP_PRIMARY_BASE`, `TFW_SWAP_SECONDARY_BASE`,
`TFW_SWAP_SLOT_LEN`; `BOOT_AB := 1` in `profile.mk`). OTA stages through an
external SPI NOR store (`OTA_STORE := spi_nor`; `TFW_OTA_STORE_*`), and the
element and `auto` images built with `OTA_STAGE=1` check the SUIT manifest
before they install (`OTA_MANIFEST := 1`; `mk/firmware.mk` leaves the check out
of the soft tier). `OTA_STAGE` follows `ETH` by default, so an `ETH=0` image has
neither the stager nor the check.

The rows that ship are `BOOT_SUPPORTED` in `mk/boot.mk`. The 2560 has four: the
element tier three ways, plain, with OTA, and with the store, and the soft tier
plain (`atmega2560:soft:soft:p256-soft:0:0`). OTA and the store together are
not a row. The measured sizes are in
[`../secure-boot/cli.md`](../secure-boot/cli.md) and
[`../ota/`](../ota/architecture.md#atmega2560-ab-by-swap-move); this page does
not copy them.

## EEPROM regions

- The platform block, `0x000`–`0x0BF`:
  [`../secure-boot/api.md`](../secure-boot/api.md#reserved-eeprom).
- The swap journal, ten bytes at `0x0E0`–`0x0E9` (`TFW_SWAP_RECORD_ADDR`).
  This one is the Mega's alone.
- `OTA_CONFIRM`'s request, 75 bytes at `0x0EA`–`0x134` (`TFW_BOOT_CONFIRM_ADDR`):
  magic, the first 8 bytes of the running image's measurement, the row key's
  64-byte confirm signature, and a CRC over the 73 bytes before it
  ([the OTA ADR](../ota/adr-ota-image-format-and-trust.md), decision 8,
  "The confirm request record").
- `0x135`–`0x13F` spare. All of `[0x000, 0x140)` is tfw-boot's
  (`TFW_BOOT_EE_LEN` in `include/tfw/boot.h`), the wire's `EEPROMReservedEnd`
  on every board, and `EEPROM_WRITE` refuses it.
- The network block, 32 bytes at `0x140`–`0x15F` (`TFW_NETCFG_ADDR`):
  [`../ethernet-transport/api.md`](../ethernet-transport/api.md).

## Flashing on the bench

The application goes in over the stock STK500v2 bootloader, through the
on-board 16U2 as an ACM device: avrdude programmer `wiring` at 115200
(`AVRDUDE_PROG`, `AVRDUDE_BAUD` in `profile.mk`). tfw-boot goes in only by
ISP. The bench board's page,
[`../development/bench/mega2560.md`](../development/bench/mega2560.md), holds
its factory record (programmer, fuses, bootloader) and the
[feature matrix](../development/bench/mega2560.md#feature-matrix): what has been
verified on the board.
`make boot-flash` reads EESAVE before any erase (`BOOT_EESAVE_FUSE`,
`BOOT_EESAVE_BIT`;
[`../development/flashing.md`](../development/flashing.md#re-provisioning-a-board-over-isp)).
