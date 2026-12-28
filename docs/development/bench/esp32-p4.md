# Bench board: ESP32-P4 PoE

> **Status: REFERENCE** · Last verified: 2026-12-27

SPEC row: `esp32-p4`. The board is `boards/esp32p4-poe/`.

How to work a Waveshare ESP32-P4 PoE board on a bench: its factory state, its
pins, the first boot of this firmware on it (HIL-0), the restore, and what has
been verified. The board may be flashed, provisioned and reconfigured. Before
any write, read it again and compare it with this page. The steps that burn an
eFuse or enable secure boot or flash encryption are owner decisions
([`../../esp32-p4/engineering.md`](../../esp32-p4/engineering.md) §3).

The part has 32 MB of flash and the board profile builds for 32 MB
(`boards/esp32p4-poe/sdkconfig.defaults`); its partitions stay in the first
16 MB ("Pins" below says why).

| | |
|---|---|
| Board | Waveshare ESP32-P4-WIFI6-POE-ETH ("Pins" below says how this is known): ESP32-P4 PoE Ethernet board with an ESP32-C6 co-processor, USB through a WCH `1a86` "USB Single Serial" bridge (a CH343). `ESP_PORT` below is its serial port |
| Chip | ESP32-P4, revision v3.2, dual core + LP core, 400 MHz, 40 MHz crystal |
| Flash | 32 MB, JEDEC manufacturer `0xC8` (GigaDevice), device `0x4019` |
| PSRAM | eFuse `PSRAM_CAP` 2, `PSRAM_VENDOR` 1 |
| Tool | esptool / espefuse v5.6.0 (pip, in a venv outside the repository) |

## The reads

All read-only, taken before the project's first write. Keep the image and the
eFuse summary outside the repository: the summary carries the part's MAC. That
directory is `<record dir>` below.

```sh
esptool --port "$ESP_PORT" chip-id
esptool --port "$ESP_PORT" flash-id
espefuse --port "$ESP_PORT" summary
esptool --port "$ESP_PORT" -b 921600 read-flash 0 ALL p4-flash-factory.bin
```

| What | SHA-256 |
|---|---|
| Whole flash, `0x0000000`–`0x1FFFFFF`, 33 554 432 bytes | `c2d4ac0f25246b053d4d25f62580578a5f2b2a37002f7cda7a9d3a548702fde0` |

This hash is `FACTORY_FLASH_SHA256` in `boards/esp32p4-poe/profile.mk`, which
the [restore](#restore) checks the image against.

## Security eFuses

No security eFuse is burned. The board is as Espressif ships a bare chip:

| eFuse | State |
|---|---|
| `SECURE_BOOT_EN` | not burned |
| `SPI_BOOT_CRYPT_CNT` (flash encryption) | `0b000`, disabled |
| `KEY_PURPOSE_0`–`5` | `USER`; `BLOCK_KEY0`–`5` all zero, read- and write-enabled |
| `SECURE_BOOT_KEY_REVOKE0`–`2` | not burned |
| `DIS_DOWNLOAD_MODE`, `ENABLE_SECURITY_DOWNLOAD` | not burned |
| `DIS_PAD_JTAG`, `DIS_USB_JTAG`, `SOFT_DIS_JTAG` | not burned / 0 |
| `WR_DIS`, `RD_DIS` | 0: no eFuse is write- or read-protected |
| `SECURE_VERSION` | 0 |
| `BLOCK_USR_DATA`, `CUSTOM_MAC` | all zero |

An eFuse cannot be put back. `make board-restore` never writes one; this table
is what the board had before the project's first eFuse write, for comparison
only.

## The factory flash

### Partition table (`0x8000`)

| Name | Type | Subtype | Offset | Size |
|---|---|---|---|---|
| `nvsfactory` | data | nvs | `0x009000` | `0x032000` (200 KB) |
| `nvs` | data | nvs | `0x03B000` | `0x0D2000` (840 KB) |
| `otadata` | data | ota | `0x10D000` | `0x002000` (8 KB) |
| `phy_init` | data | phy | `0x10F000` | `0x001000` (4 KB) |
| `factory` | app | factory | `0x110000` | `0x900000` (9 MB) |
| `storage` | data | spiffs (`0x82`) | `0xA10000` | `0x500000` (5 MB) |

One application slot and no `ota_0`/`ota_1`: the factory layout cannot take an
OTA update as shipped. The restore writes this table back with the rest of the
flash, whatever layout the project's images used in between.

### The bootloader's and the application's identity

Read from the ESP-IDF descriptors in each image's first segment.

| Image | Offset | Descriptor |
|---|---|---|
| Second-stage bootloader | `0x2000` | `esp_bootloader_desc_t` version 1, ESP-IDF `v5.5.4-dirty`, built `Jun  4 2026 11:15:04` |
| Application (`factory`) | `0x110000` | `esp_app_desc_t`: project `esp-brookesia`, version `1`, ESP-IDF `v5.5.4-dirty`, built `Jun  4 2026 11:14:56` |

The vendor's demo is Espressif's ESP-Brookesia UI framework, built from a
modified (`-dirty`) ESP-IDF v5.5.4 tree. This project pins v5.5.5
(`ESP_IDF_VERSION` in `mk/arch/esp32.mk`). A `-dirty` build cannot be rebuilt
byte for byte from a published tree, so the restore uses the image read off
the board, not a rebuild.

## Pins

Source: Waveshare's *ESP32-P4-WIFI6-POE-ETH Schematic*, listed by title and
URL in [`../../reference/README.md`](../../reference/README.md) ("Board
sources"; no licence is published, so no copy). The board is that model by
inference, because the record did not note the silkscreen. The schematic's
flash is a GD25Q256 (32 MB, JEDEC `0xC8` `0x4019`, as read above), its USB
bridge a CH343P (WCH `1a86`), its PHY an IP101GRI, its co-processor an
ESP32-C6-MINI-1U, and the vendor's ESP-Brookesia demo is the factory app.
The ESP32-P4-NANO, its smaller sibling, has a GD25Q128 (16 MB): that does not
match this part. The
vendor's wiki lists "16MB Nor Flash" in its feature list and 32 MB in its
hardware description; the schematic and the read agree on 32 MB.

`U11` is the IP101GRI, `P6` the 40-pin header.

| GPIO | Profile | Schematic |
|---|---|---|
| 28, 29, 30 | RMII `CRS_DV`, `RXD0`, `RXD1` | `U11` pins 19, 18, 17 |
| 34, 35 | RMII `TXD0`, `TXD1` | `U11` pins 9, 8; 35 is also the BOOT key (a strap) |
| 49 | RMII `TX_EN` | `U11` pin 5 |
| 50 | RMII clock in | `U11` pins 10 and 14 (`50M_CLKI`, `50M_CLKO`): the PHY makes 50 MHz from its 25 MHz crystal `Y3`, so the EMAC's clock is external |
| 31, 52 | MDC, MDIO | `U11` pins 22, 23 |
| 51 | PHY reset | `U11` pin 32 |
| — | PHY address 1 | `PHY_AD0` (`U11` pin 11) pulled up through `R75`, `PHY_AD3` (pin 12) down through `R72`, the other straps fitted NC |
| 54 | C6 enable | `R54` to the C6's `CHIP_PU` |
| 14–19 | C6 SDIO (reserved) | C6 module pins 26, 27, 28, 29, 25, 24 |
| 37, 38 | UART0 console (reserved) | the CH343P and header `H2` |
| 7, 8 | I2C SDA, SCL | `P6` pins 4, 6; also the ES8311 codec, header `H1` and the camera and display connectors |
| 46, 47, 48 | SPI MOSI, MISO, SCK | `P6` pins 35, 38, 34 |
| 2, 3, 4, 5 | LEDC 0–3 | `P6` pins 22, 20, 17, 15 |
| 6 | digital, tone | `P6` pin 16; also `R52` to the C6's `IO2` (the C6 is held in reset) |
| 20, 21, 22, 23 | ADC1 4–7 | `P6` pins 14, 12, 11, 8 |
| 32, 33 | digital | `P6` pins 25, 30 |
| 53 | digital | `P6` pin 36; also `R71` to `PA_CTRL`, the NS4150B speaker amplifier's enable |

Also on the board, and so reserved: the ES8311's I2S (9–13), the SD card
(39–44, and 45 its power switch `Q1`), the 32 kHz crystal (0, 1), the strap 36,
and USB full-speed 24–27, which `P6` brings out but the profile keeps. The
board has no user LED.

The vendor's own Ethernet example (`waveshareteam/ESP32-P4-Platform`,
`examples/esp-idf/11_ethernetbasic`, its `ethernet_init` Kconfig) defaults to
the same MDC 31, MDIO 52, reset 51 and PHY address 1.

Not confirmed here: the model, until the silkscreen is read; the ADC1 channel
of each GPIO, which is the chip's map, not the board's. PHY address 1 follows
from the straps, and the link-up on the board confirms it.

**Flash size.** The profile builds for 32 MB (`CONFIG_ESPTOOLPY_FLASHSIZE_32MB`).
In ESP-IDF v5.5.5 that turns on the bootloader's 32-bit flash addressing
(`BOOTLOADER_FLASH_32BIT_ADDR`, `components/bootloader/Kconfig.projbuild`);
mapping an app through the cache above 16 MB is a separate, experimental
option (`BOOTLOADER_CACHE_32BIT_ADDR_QUAD_FLASH`) left off. So
`partitions.csv` is unchanged: the table at `0x10000`, the slots ending at
`0xC20000`. The v3.2 chip needs no revision override: v5.5.5's P4 defaults
accept v3.1 to v3.99 (`components/esp_hw_support/port/esp32p4/Kconfig.hw_support`).

## HIL-0

The first boot of this firmware on the board. It writes flash only and **no
eFuse**: the overlay turns off the two ESP-IDF features whose first boot burns
one, layer 0 burns none (with no `HMAC_UP` key it hands off tier `none`),
`esptool write-flash` never touches an eFuse, and `espefuse` is run for
`summary` only.

**Gate.** Layer 0 checks the ES256 signature of the image step 3 writes at
every boot, against the key pin baked into `tfw_plat`. Step 3 waits for
the network: the host that runs `wirecheck` must reach the board's network directly, where step 2's static address puts the board (step
4). Steps 1 and 2 need neither the network nor a write.

The overlay is [`boards/esp32p4-poe/sdkconfig.hil0`](../../../boards/esp32p4-poe/sdkconfig.hil0):
`CONFIG_SECURE_BOOT=n`, `CONFIG_SECURE_FLASH_ENC_ENABLED=n`, and
`CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y` with the RSA scheme. The last
keeps the app built signed and with the `--secure-pad-v2` zero segment that
`l0_seal.py` grows for trailer v1 (it refuses an image without it) while
nothing on the part enables secure boot; the bootloader does not check the
app's RSA signature (`CONFIG_SECURE_SIGNED_ON_BOOT_NO_SECURE_BOOT=n`). Layer
0's ES256 check is not a Kconfig setting, and the file leaves it on. The tier is
`CRYPTO=none` on the build line.

1. **Re-read and compare.** Into a fresh directory outside the repository:

   ```sh
   esptool --port $ESP_PORT chip-id
   esptool --port $ESP_PORT flash-id
   espefuse --port $ESP_PORT summary
   esptool --port $ESP_PORT -b 921600 read-flash 0 ALL p4-flash-before.bin
   sha256sum p4-flash-before.bin
   ```

   Revision v3.2, flash `0xC8` `0x4019`, every row of "Security eFuses"
   unchanged, and the SHA-256 equal to the record's. Any difference stops the
   run before a write.

2. **Build.**

   ```sh
   make esp32-build BOARD=esp32p4-poe CRYPTO=none \
     ESP_SDKCONFIG_EXTRA="boards/esp32p4-poe/sdkconfig.hil0 $HOME/p4-static.defaults"
   ```

   `ESP_SDKCONFIG_EXTRA` takes a space-separated list, applied in the order
   given after the board's `sdkconfig.defaults`; a file that does not exist
   stops the build with its name. The second file is the board's
   static-address overlay. It lives in `$HOME` and never
   enters this tree. Its form, with placeholders for the values
   (`mk/arch/esp32/main/Kconfig.projbuild` declares the keys):

   ```
   CONFIG_TFW_ETH_STATIC_IP=y
   CONFIG_TFW_ETH_IP_ADDR="<the board's address>"
   CONFIG_TFW_ETH_NETMASK="<the bench network's netmask>"
   ```

   `CONFIG_TFW_ETH_GATEWAY` is left unset. The board then keeps the Kconfig
   default, a documentation address that nothing is routed through, because
   the host is on the board's network. An empty string would not do:
   the build (`mk/arch/esp32/main/CMakeLists.txt`) refuses a value that is not
   a dotted quad.

   Output in `build/esp32/esp32p4-poe-esp32p4-none/`. Its `sdkconfig` must say
   secure boot and flash encryption are not set, `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y`,
   and `CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y`.

3. **Flash these four, erase five data partitions, nothing else.** From
   that build directory:

   ```sh
   esptool --chip esp32p4 --port $ESP_PORT erase-region 0x12000 0x7000
   esptool --chip esp32p4 --port $ESP_PORT write-flash \
     0x2000  idf/bootloader/bootloader.bin \
     0x10000 idf/partition_table/partition-table.bin \
     0x11000 tfw_plat.bin \
     0x20000 trusted-firmware.bin
   ```

   `tfw_plat.bin` and `trusted-firmware.bin` are both written by step 2's
   `esp32-build` (`mk/arch/esp32-targets.mk`). `tfw_plat.bin` is the platform
   block `tfwprov --bake-eeprom` bakes with the pin of the image key
   `l0_seal.py keyslot` compiles into the bootloader, and with platform-bake's
   neutral test serial unless `SERIAL=` is given (never a device's in this
   tree). `trusted-firmware.bin` here, not `idf/trusted-firmware.bin`, is the
   app `l0_seal.py seal` sealed with trailer v1 and the SUIT envelope; the one
   under `idf/` has no trailer, and layer 0 refuses it.

   `tfw_auth` (`0x16000`) is not written: it holds the record of an
   `OTA_AUTH`, and layer 0 reads it only for an app on trial after an
   `OTA_ACTIVATE` (`boot/hal/esp32/boot_l0.c`). A write-flashed app is not on
   trial. The erase covers it with `tfw_id`, `tfw_eeprom`, `otadata` and
   `tfw_floor` (`0x12000` to `0x18FFF`) because in the factory layout those
   sectors lie inside `nvsfactory` and still hold its bytes. With `otadata`
   erased the bootloader boots `ota_0`; with `tfw_auth` erased there is no
   stale record; with `tfw_eeprom` erased the EEPROM capability reads blank;
   with `tfw_floor` erased the rollback floor is 0. Layer 0 takes any other
   bytes in both copies of the floor for a damaged record and boots nothing
   (`the rollback floor is unreadable`). The restore in step 5 writes the whole
   factory image back over all of it.

4. **Checks.** The console (UART0, through the CH343P) shows layer 0's line
   that the part has no UDS, then the IP101 link up with the address the
   board took (`link up, address …, wire on tcp/21574`). That address is the
   one in step 2's static-address overlay, and the line is the check that it
   took: a different address, or no link-up line, stops the run. The host reaches the board's network directly, with no gateway between them.
   Take the address from the overlay, and never write it into this tree:

   ```sh
   P4_ADDR=<CONFIG_TFW_ETH_IP_ADDR from the overlay, as on the link-up line>
   cd test/integration/esp32 && go build -o ../../../build/esp32/wirecheck ./wirecheck && cd -
   build/esp32/wirecheck -addr $P4_ADDR:21574 -board 0x80 -tier 0
   ```

   Over the Ethernet link `wirecheck` round-trips a PING, checks CAPS (board
   id `0x80`, tier 0, `none`) and reads SYS_INFO; it exits non-zero on any
   failure.

5. **Restore and re-read.**

   ```sh
   make board-restore BOARD=esp32p4-poe ESP_PORT=$ESP_PORT BOARD_RESTORE_IMAGE=<record dir>/p4-flash-factory.bin
   esptool --port $ESP_PORT -b 921600 read-flash 0 ALL p4-flash-after.bin
   sha256sum p4-flash-after.bin
   espefuse --port $ESP_PORT summary
   ```

   The SHA-256 equals the record's, and the eFuses are still as in step 1:
   with step 1's summary saved as `efuse-before.txt` and this one as
   `efuse-after.txt`, `python3 scripts/efuse_summary.py diff efuse-before.txt
   efuse-after.txt` exits 0 and prints nothing.

### Rules for a run

- **A board that has run this project's image is not in its factory state.** Its
  whole-flash hash differs from the record's, so step 1 stops the run. Compare
  the eFuses with [the table](#security-efuses), keep the new whole-flash read
  as that run's before record, and decide the write on it. The factory image
  stays the restore image.
- **Save `espefuse summary` before and after every write**, and compare the two
  with `scripts/efuse_summary.py diff`. No `espefuse` command that writes
  is part of a run here.
- **A later application goes in alone**, at `0x20000`, and boots only if it is
  sealed with the image key the board's bootloader holds. Any other key ends in
  `refused by the trailer gate (status 14)` and a reset loop. Changing the key
  is [the provisioning procedure](../../boards/esp32p4-provisioning.md).
- **The board needs an address.** Without the static overlay the image asks for
  a DHCP lease; on a network with no DHCP server the console stops at
  `ethernet attached to netif` and there is nothing for `wirecheck` to reach.
- **Reset with EN through RTS and IO0 high, and send no serial break.**
- `install.sh esp32p4` leaves cmake and ninja to a Linux host. Install them with
  `idf_tools.py install cmake ninja`, or `esp32-build` stops with
  `"cmake" must be available on the PATH`.
- Use esptool 5.6; esptool 4.7 hangs on this chip. On a `/dev/serial/by-id`
  path it prints a `NOTE` that it cannot resolve the port's USB IDs, which is
  harmless.
- The bootloader starts at `0x2000` and the table is at `0x10000`, so 56 KiB is
  its ceiling. The HIL-0 bootloader is 33 264 bytes.

<a id="runs"></a>
<a id="row-48-flash-layer-0-boot-check-wire-over-ethernet"></a>
<a id="row-48-the-wire-over-ethernet-on-vlan-101"></a>

## Runs on the board: feature matrix

The newest result of each check of HIL-0 and of the self-check image. All are on
`CRYPTO=none` images with [the HIL-0 overlay](#hil-0). The `make hw-test` rows
and the OTA lifecycle are in
[the board page's matrix](../../boards/esp32p4-poe.md#feature-matrix).

| Feature | Verified on the board | Record |
|---|---|---|
| Factory record: chip, flash and eFuse reads | Yes, read again before the first write and equal | #48 |
| HIL-0 flash: the erase and the four images | Yes, esptool verified each image's hash | #48 |
| Layer 0 checks the application at boot | Yes. `tfw-l0: app at 0x20000 verified`, then `no HMAC_UP key in eFuse: this part has no UDS` | #48 |
| Board id in the sealed trailer | Yes. `0x80`, read back from flash | #52 |
| Ethernet link at a static address | Yes. `tfw-eth: link up`, at the overlay's address, with PHY address 1 | #48 |
| The wire over TCP, `wirecheck` | Yes. PING, CAPS (board `0x80`, tier 0, features `0x7ff`), SYS_INFO, and `ATTEST` refused as unsupported | #48 |
| No eFuse moved | Yes. `espefuse summary` before and after shows no changed eFuse | #48 |
| Whole-flash restore, `make board-restore` | Yes. The factory hash read back after a HIL-0 run | #48 |
| Provisioning with the development image key | Yes, by [the procedure](../../boards/esp32p4-provisioning.md) without its erase step | #48 |
| Self-check: C6 enable | Yes. GPIO 54's pad reads low. The C6's own `CHIP_PU` was not probed | #48 |
| Self-check: GPIO | Yes. GPIO32 driven high and low, read back each time | #48 |
| Self-check: ADC | Partly. A floating GPIO20 gives a reading in range; no known voltage was measured | #48 |
| Self-check: PWM | Partly. The LEDC duty register on GPIO2 reads back; no signal was measured | #48 |
| Self-check: tone | Partly. Start and stop on GPIO6 return OK; the frequency was not measured here | #48 |
| Self-check: pulse capture | Partly. A silent GPIO33 times out as it should; no pulse was measured | #48 |
| Self-check: EEPROM | Yes. A pattern in `tfw_eeprom` reads back, and the whole 4 KB sector is put back equal | #48 |
| Self-check: I2C | Partly. A probe of the unused address `0x08` gets a NACK | #48 |
| Self-check: SPI | Partly. A two-byte transfer returns OK. The image's read-back of its own bytes is **not verified** | #48, #569 |
| Self-check: 1-Wire | Partly. No presence and `0xff` on an empty pin; no device was read | #48 |

The self-check is an image built with `CONFIG_TFW_PERIPH_SELFCHECK=y`, off by
default. It runs once at boot, before the wire starts, on pins the board leaves
unconnected, and prints one `tfw-selfcheck:` line a check
(`src/hal/esp32/hal_selfcheck.c`). Flash main's image again after it.

## What is not met yet

- **Secure boot v2, flash encryption and an identity from the eFuse UDS.** Each
  burns eFuses, which cannot be put back, so each is an owner decision.
  The tools for the identity are built: a `PROVISION=1` image of the `hmac-p256`
  tier burns the UDS when it gets `PROV_GENKEY`, and `tfwprov --commit` sends
  that command ([`cli.md`](../../device-provisioning/cli.md)). Do not send it to
  this board without that decision; `tfwprov --dry-run` burns nothing.
- **The peripherals against a known signal or device.** The lines marked
  "Partly" need a voltage, a pulse, a jumper or a device on the header.

## Restore

```sh
make board-restore BOARD=esp32p4-poe ESP_PORT=<by-id path> BOARD_RESTORE_IMAGE=<record dir>/p4-flash-factory.bin
```

| | |
|---|---|
| Image | the whole-flash read above, 33 554 432 bytes |
| Checked | size against `FACTORY_FLASH_BYTES`, SHA-256 against `FACTORY_FLASH_SHA256`, both in `boards/esp32p4-poe/profile.mk` |
| Written | `esptool write-flash --flash-size keep 0x0 <image>`; esptool checks each region's hash after the write |
| eFuses | never touched |

The target refuses an image of the wrong size or hash before it opens the port.
It restores the flash only: anything the project burns into eFuses (a secure
boot key digest, the UDS in the `HMAC_UP` key block, flash encryption) stays,
and an image that does not match those eFuses will not boot. Restore before
burning any of them, or record here what was burned.
