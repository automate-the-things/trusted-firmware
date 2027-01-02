# esp32p4-poe (ESP32-P4 PoE Ethernet)

> **Status: REFERENCE** · Last verified: 2026-12-27

SPEC row: `esp32-p4`. Scope: `boards/esp32p4-poe/`. A summary of what the
board files say, with each value cited to where the build reads it. The
normative contract is [`adding-a-board.md`](adding-a-board.md); where this
page and a board file disagree, the board file is right and this page is the
defect.

Waveshare's ESP32-P4-WIFI6-POE-ETH on the bench, with an ESP32-C6
co-processor this firmware holds in reset — no firmware of ours runs on it and
its radio is never enabled (`profile.mk:4`; the C6's enable line at
`board_profile.h:66`–`69`, held low from the first instruction of
`tfw_hal_init`). The row is `esp32-p4` of [`../SPEC.md`](../SPEC.md). The
board runs this firmware (bench HIL-0,
[`../development/bench/esp32-p4.md`](../development/bench/esp32-p4.md)); what has run on
it is in "Feature matrix". The port is also exercised on Espressif's QEMU ([`esp32-qemu.md`](esp32-qemu.md)).

## The part

| | Value | Source |
|---|---|---|
| MCU | ESP32-P4, `ESP_TARGET=esp32p4` | `profile.mk:7`–`8` |
| Ethernet | the P4's own EMAC and an IP101GRI PHY over RMII, the 50 MHz clock coming in on GPIO50 from the PHY, which makes it from its own 25 MHz crystal; PHY address 1, the PHY's strapping | `board_profile.h:51`–`64`; `sdkconfig.defaults:4`, `:15`–`17` |
| Flash | 32 MB — a GD25Q256 in the vendor schematic, JEDEC `0xC8` `0x4019` read on the bench | `sdkconfig.defaults:10`–`11`, `:18`; `partitions.csv:4` |
| Flash geometry | `TFW_FLASH_TOTAL` 16 MiB, the trailer parser's bound; the part is laid out in its first 16 MB because ESP-IDF v5.5.5 maps an app through the cache only below that on quad flash | `board_profile.h:93`–`98`, `:99`; `partitions.csv:4`, `:7`–`9` |
| EEPROM | 4 096 bytes, the `tfw_eeprom` partition | `board_profile.h:43`; `partitions.csv:15` |
| Secure boot | ESP-IDF's secure boot v2 with an RSA image signature, outside our DICE chain; layer 0 verifies the ES256 trailer with the ROM's ECDSA, because micro-ecc does not fit the P4 bootloader's iram_loader_seg | `profile.mk:12`–`13` |
| Flash encryption | on, in release mode, on top of secure boot v2; release mode is permanent once the first boot burns it | `sdkconfig.defaults:4`–`8`, `:28`–`29` |

The factory state — 33 554 432 bytes, SHA-256 `c2d4ac…0fde0`, read before the
project's first write — is in `profile.mk:21`–`23`;
`make board-restore` writes it back. The bench record, including the eFuse
state (no security fuse burned) and the pin table checked against the vendor
schematic, is [`../development/bench/esp32-p4.md`](../development/bench/esp32-p4.md);
the schematic is listed by title and URL in
[`../reference/README.md`](../reference/README.md) ("Board sources").

The OTA trial deadline is 60 s, as each AVR board with a boot section
(`board_profile.h:83`–`86`).

## The partitions

`partitions.csv`, the 32 MB part laid out in its first 16 MB: two OTA slots of
6 MB and ESP-IDF's OTA data, plus the five `tfw_*` data partitions this
firmware's, `tfw_plat`, `tfw_id`, `tfw_eeprom`, `tfw_auth` and `tfw_floor`
(`src/hal/esp32/hal_esp32.h`). With flash encryption off, as for bench HIL-0,
ESP-IDF ignores the `encrypted` flag. The last slot ends at `0xC20000`; the
space above stays free for data (`partitions.csv:4`–`11`, `:13`–`20`).

`tfw_floor` (`0x17000`, 8 KB, not encrypted, `partitions.csv:18`) holds layer
0's software anti-rollback floor: two copies of a CRC-checked record, raised
only by layer 0 after it verifies a confirm (`boot/hal/esp32/l0_floor_store.c`,
`boot/hal/esp32/boot_l0.c`), read by the application at `OTA_ACTIVATE` and
`OTA_INFO` (`src/hal/esp32/hal_ota.c`). No eFuse holds this board's floor: the
fuse-backed floor is behind `TFW_L0_FUSE_FLOOR`, off for this board
(`mk/arch/esp32-targets.mk`), and burning it waits for the owner. OTA
replaces the application only, so a board flashed with a table that has no
`tfw_floor` takes the floor by one serial reflash of the bootloader, the
partition table and the application together, all from the same build. Until
then a new application on the old table reads the eFuse secure version as
its floor. Two damaged copies refuse every image; recovery is a serial erase
of `tfw_floor` ([../ota/user.md](../ota/user.md#the-esp32-floor)).

## Board id

`0x80`, the first id in the ESP32 range of the
[board-id registry](board-id-registry.md) (`board_profile.h:23`). The SUIT
class id is UUIDv5 `b7535d26-c463-598f-a55f-ecc936e674e1`
(`board_profile.h:26`–`29`).

## Pins in summary

| | Value | Source |
|---|---|---|
| Pins | 17, the GPIOs the board brings out on its 40-pin header less the reserved ones — GPIO 2, 3, 4, 5, 6, 7, 8, 20, 21, 22, 23, 32, 33, 46, 47, 48, 53 | `board_profile.h:39`; `board.c:20`–`37` |
| Ports | 2: GPIO 0–31 and 32–54; a pin's GPIO is base plus bit | `board_profile.h:40`; `board.c:9`–`13` |
| PWM | 4 units, LEDC channels 0–3 on timer 0 (the low-speed group only); the tone generator takes the last timer and channel | `board_profile.h:41`; `board.c:40`–`47` |
| ADC | 8 channels: ADC1 channels 0–7, GPIO 16+n; four of them on the header, 20–23 | `board_profile.h:42`; `board.c:19`, `:28`–`31` |
| Tone | GPIO6, the first pin with no PWM channel, through LEDC. It also runs to the C6's IO2, harmless while the C6 is held in reset | `board_profile.h:71`–`73`; `board.c:17`, `:25` |
| Buses | I2C on the header's GPIO 7/8, shared on the board with the ES8311 codec and the camera and display connectors; SPI on 46/47/48 | `board_profile.h:75`–`81`; `board.c:26`–`27`, `:34`–`36` |
| GPIO53 | also the speaker amplifier's enable: driving it high switches the amplifier on | `board.c:18`–`19`, `:37` |

**Reserved, so absent from the pin table:** the RMII lines and the IP101's
MDC/MDIO/reset (28–31, 34, 35, 49–52; 35 is also the BOOT key), the C6's SDIO
(14–19) and its enable (54), USB (24–27, on the header but the P4's
full-speed pins), the console UART0 (37, 38, to the CH343P bridge), strap 36,
the ES8311 codec's I2S (9–13), the SD card (39–45) and the 32 kHz crystal
(0, 1) (`board_profile.h:12`–`17`).

## Building and HIL-0

Built by `make esp32-build BOARD=esp32p4-poe` — never by `make firmware`, and
never in `make ci`, whose image has no ESP-IDF (`profile.mk:5`–`6`); the
default tier is the part's crypto tier, `hmac-p256` (`profile.mk:9`–`10`).
`ATTEST` signs with the P-256 DeviceID the `hmac-p256` tier derives from the
eFuse UDS; a tier with no UDS answers it NOT_PROVISIONED or UNSUPPORTED
(`board_profile.h:45`–`49`). `ATTEST_CERT` and `ATTEST_CSR` mint the DICE
alias certificate and its possession request with the same key on that tier,
for go-xkms device-attest-01; with no UDS they answer NOT_PROVISIONED
(`mk/firmware.mk`, the architecture tier's branch). The default image also links
the operator session (`profile.mk:15`–`16`), so `OTA_ACTIVATE` and `OTA_CONFIRM`
need an operator signature. With no UDS in eFuse its `CAPS` reports the
secure-element tier and no algorithm, and no operator signature verifies, so no
session opens (`src/hal/esp32/crypto_hmac_p256.c`).

The bench HIL-0 image is not the default one. It is built `CRYPTO=none`, which
has no identity and no operator session, with
the overlay `boards/esp32p4-poe/sdkconfig.hil0`, which turns off secure boot
and flash encryption so first boot burns no eFuse, while the app is still
built signed with the `--secure-pad-v2` segment that `l0_seal.py` grows for the
trailer and re-signs
([`../development/bench/esp32-p4.md`](../development/bench/esp32-p4.md)
"HIL-0"; `sdkconfig.hil0:11`–`33`).

**Provisioning**: writing the bootloader, partition table and `tfw_plat`
for a new board or a new image key is its own procedure,
[`esp32p4-provisioning.md`](esp32p4-provisioning.md).

## Feature matrix

How a row is run:

```
make hw-test BOARD=esp32p4-poe PORT=tcp:<board>:21574 HW_TEST_RUN='^TestFirmware<Row>$'
```

- The wire on this board is the TCP server of `src/hal/esp32/hal_uart.c`, so
  the serial console answers no PING. Leave `HW_TEST_RUN` out to run the whole
  list. It must name a test: `CAPS` matches none.
- The image is the HIL-0 image of "Building and HIL-0": `make esp32-build
  BOARD=esp32p4-poe CRYPTO=none
  ESP_SDKCONFIG_EXTRA=boards/esp32p4-poe/sdkconfig.hil0`, or `CRYPTO=soft` for
  the soft tier. Every result below is from one of the two; no run of the
  default `hmac-p256` image is recorded here. With no static-address overlay it
  takes its address by DHCP; read that from the `tfw-eth: link up` line on the
  console.
- Check that the build's `sdkconfig` has `CONFIG_SECURE_BOOT` and
  `CONFIG_SECURE_FLASH_ENC_ENABLED` not set before you write it: with either one
  on, the first boot burns eFuses.
- A new application on a provisioned board is an app-only write: `esptool
  write-flash 0x20000 trusted-firmware.bin`, sealed with the image key the
  board's bootloader holds. It writes no bootloader, partition table or
  `tfw_plat`, and erases nothing; those are
  [provisioning](esp32p4-provisioning.md).
- Take `espefuse summary` before and after. No eFuse moved in any run below.
- Reset with `HW_RESET=cmd:<EN pulse through RTS, IO0 high>`. `RESET_PORT` also
  resets the board, but the link then comes up later than the boot-event row
  waits.

"Verified" is a run on the board. A row that passes without checking a known
input is listed as not measured.

| SPEC row | Feature | Result on the board | Record |
|---|---|---|---|
| esp32-p4 | Boot, layer 0, Ethernet link | verified: `tfw-l0: app at 0x20000 verified`, then `tfw-eth: link up` | #539 |
| esp32-p4 | Wire over the P4's EMAC, board as server | verified: rows `Ping`, `PingAfterAMalformedBurst`, `Sys` | #539 |
| esp32-p4 | Ethernet DHCP lease | verified on an image with no static address. An app sealed with an image key other than the one the board's bootloader holds is refused: `Signature Check Failed`, `tfw-l0: app at 0x20000 refused by the trailer gate (status 14): no CDI`, then `no app passed the gate` and a reset loop. Such an app boots only with the bootloader and table from its own build ([`esp32p4-provisioning.md`](esp32p4-provisioning.md)) | #539 |
| esp32-p4 | CAPS over TCP, I2C_CONFIG | verified: rows `Caps`, `I2CConfig` | #539, #564, #576 |
| esp32-p4 | GPIO | verified: rows `Write`, `Timer` on GPIO32 and GPIO33 | #539 |
| esp32-p4 | ADC (ADC1) | **not measured.** Row `Analog` passes, but it checks no known input. Channels 0–3 (GPIO16–19) are the C6's SDIO and not in the table | #539 |
| esp32-p4 | I2C (header 7/8) | verified: row `I2C`, and a scan of 0x08–0x77 that refuses the reserved 0x60 and finds only 0x18, the ES8311 codec, whose chip ID registers 0xFD and 0xFE read `83` and `11` | #546 |
| esp32-p4 | SPI (46/47/48) | **not verified.** Row `SPIConfig` passes, but it only records the configuration; no transfer against a target or a loopback is recorded | #569 |
| esp32-p4 | 1-Wire, pulse-in | **not measured.** Rows `OneWire` and `PulseIn` pass on a silent pin, so a detector that always answers "absent" passes too | #539 |
| esp32-p4 | Refusals of families CAPS lacks | verified: rows `RefusesTheAuthSessionItsCapsLacks`, `RefusesAttestCSRItsCapsLacks` | #539 |
| esp32-p4 | PWM (LEDC 0–3) | **not measured.** Rows `Pin` and `PWM` pass, but the check of period and high time (`pwmCaptureFits`, within 5%) has not run on the board, and channels 1, 2 and 3 are never driven. The header has no LED (#574) | #547, #564 |
| esp32-p4 | Tone (GPIO6) | verified: 1 kHz read back on the same pin within 5%, and no edge after NOTONE | #548 |
| esp32-p4 | EEPROM (`tfw_eeprom`) | verified on the soft and the none tier. On the none tier a reserved read is answered (#575) | #564, #539 |
| esp32-p4 | ATTEST unprovisioned | verified: refused NOT_PROVISIONED on the soft tier and UNSUPPORTED (`0x7`) on the none tier | #564, #539 |
| esp32-p4 | Boot event after a reset | verified with `HW_RESET`; fails with `RESET_PORT` (row `PingDeliversTheBootEventWithNoBootWait`) | #583 |
| esp32-p4 | CLI CAPS through the port | **not verified.** Row `ElementWithoutTheCapsBitIsRefusedAsUnsupported` hung, and has not run on the board since | #546 |
| esp32-p4 | Wire over Ethernet, board dials (`HW_ETH`) | **not run** (rows `TestEthernet*`) | #48 |
| esp32-p4, ota | OTA write over the wire | verified by hand: `tfwctl ota-stage --activate` with the build's sealed image, into each slot. Row `OTAAuthLetsTheCommandPastTheGate` fails: it stages its own image, which no image key seals | #564, #640 |
| esp32-p4, ota | OTA activate gate on the soft tier | verified: row `SoftTierOTAActivateWithoutOTAAuthIsAuthRequired` | #564 |
| esp32-p4, ota | OTA_INFO | verified by hand on the soft tier: two slots, and flags `0x00` settled, `0x04` on trial, `0x01` after a fall-back. Row `OTAInfo` fails: it wants an element-tier peer | #564, #640 |
| esp32-p4, ota | OTA trial, confirm, roll back | verified by hand on the soft tier: trial and confirm in both slots, and a reset with no confirm goes back from `ota_1` to `ota_0`. Rows `OTAActivate` and `OTAConfirm` do not apply to this tier (#563) | #564 |
| esp32-p4, ota | OTA on the `CRYPTO=none` image | **not run**: that image has no operator session | #562, #568 |
| esp32-p4, ota | OTA behind the operator session, on the default `hmac-p256` image | **not run**: with no UDS in eFuse no session opens | #48 |
| esp32-p4 | Secure boot v2, flash encryption | **not run**: each burns eFuses, an owner decision | #48 |
| esp32-p4 | UDS / HMAC DICE identity (`hmac-p256`) | **not run**: it needs the UDS written to an eFuse key block, an owner decision | #48 |
| esp32 | The ESP-IDF port on the P4 | verified in part: the rows above | #48 |

### SPI loopback

The SPI row moves only on a recorded transfer. Fit one jumper from GPIO46
(MOSI) to GPIO47 (MISO), with nothing else on the bus, and leave GPIO48 (SCK)
free. Then:

```
make hw-test BOARD=esp32p4-poe PORT=<dev> HW_SPI_LOOPBACK=1 HW_TEST_RUN='^TestFirmwareSPILoopback$'
```

`TestFirmwareSPILoopback` uses GPIO33 (pin 12) as the select and asserts that
each transfer, MSB first and LSB first, reads back the bytes sent. It skips
unless `HW_SPI_LOOPBACK=1` declares the jumper.

The bench self-check (`CONFIG_TFW_PERIPH_SELFCHECK`) needs no jumper: the GPIO
matrix routes SPI2's MISO input to the MOSI pad for one transfer. A pass shows
the controller and the MOSI pad. It does not show the MISO pad, the header or a
peripheral. No board run of it is recorded.

## What is not met yet

- **PWM**: no measured duty or frequency on any LEDC channel.
- **ADC**: no result checked against a known input voltage.
- **SPI**: no recorded bus transfer (#569).
- **1-Wire and pulse-in**: no device answering presence, and no known pulse
  measured.
- **The boot event after a `RESET_PORT` reset** does not reach the wire within
  the row's wait. With `HW_RESET` it does (#583).
- **The CLI CAPS row** needs a run on the board.
- **The board-dials Ethernet rows** have not run.
- **OTA host rows**: `OTAAuthLetsTheCommandPastTheGate` and `OTAInfo` fail on
  their own image and tier (#640). The trial, confirm and roll back rows do not
  apply to the soft tier (#563), so none is owed.
- **Secure boot v2, flash encryption and the identity keyed from the UDS** need
  eFuse writes and wait for the owner.
