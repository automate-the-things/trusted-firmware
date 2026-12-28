# esp32p4-poe: provisioning (bootloader, partition table, `tfw_plat`)

> **Status: REFERENCE** · Last verified: 2026-12-27

SPEC row: `esp32-p4`. Scope: `boards/esp32p4-poe/`.

Provisioning writes everything below the app: the second-stage bootloader
with layer 0 in it, the partition table, and the `tfw_plat` platform block,
then a sealed app on top. It is its own procedure and never
part of a feature PR's hardware evidence: an Ethernet or feature run flashes
the app alone onto a board already provisioned. The board page is
[`esp32p4-poe.md`](esp32p4-poe.md); the bench record with each run is
[`../development/bench/esp32-p4.md`](../development/bench/esp32-p4.md)
("HIL-0", step 3).

## When it is needed

- **A new board**, or one still on its factory image: the factory bootloader
  holds no layer 0 and the factory table is not this firmware's
  (`boards/esp32p4-poe/partitions.csv`).
- **A new image key**: the bootloader holds the public half of layer 0's
  image key and `tfw_plat` holds its pin, so a build with another key needs
  both rewritten before its app will boot.

Anything else is an app-only flash of `ota_0` (`0x20000`), which needs no
provisioning as long as the app is sealed with the key the board already
holds.

## The image key

`make esp32-build` uses two keys (`mk/arch/esp32-targets.mk`, `esp32-build`):

- `ESP_IMAGE_KEY`, layer 0's ES256 image key. With none given it is the
  development-only key committed in `test/testdata/keys/`
  (`DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem`, see its `README.md`):
  public, for tests and the bench only, and refused by a production build
  (`ESP_PRODUCTION=1`). A named key that does not exist stops the build;
  none is generated. `l0_seal.py keyslot` compiles its public half into the
  bootloader and prints its pin, which `tfwprov --bake-eeprom --pubkey-hash`
  bakes into `tfw_plat.bin`; `l0_seal.py seal --image-key` signs the app's
  trailer v1 with it.
- `secure_boot_signing_key.pem` in `build/esp32/keys/`, the RSA-3072 key the
  app is signed with (`CONFIG_SECURE_BOOT_SIGNING_KEY`), generated there on
  the first build if absent and re-signed by `l0_seal.py seal --sign-key`
  after the trailer is added.

The signing key is not committed: every ESP32 image in that build directory
shares it, and a fresh clone or a removed `build/esp32/keys/` gets a new one
on its next build. Bench boards are provisioned with the development image
key, so every clone seals apps they accept. A board provisioned with a key of
its own needs that key kept outside the tree and named with `ESP_IMAGE_KEY`
for each of its builds.

Every later app-only flash must be sealed with the same image key. Layer 0
checks the trailer against the key compiled into the bootloader on the
board; an app sealed with any other key is refused (`Signature Check Failed`,
then `tfw-l0: app at 0x20000 refused by the trailer gate`, `no app passed
the gate` and a reset loop: the "Ethernet DHCP lease" row of
[`esp32p4-poe.md`](esp32p4-poe.md#feature-matrix)). The cure is not a
bootloader rewrite in a feature run: it is this procedure, done once, with
the key then kept.

## The operator key

For a part that has a UDS, on the `hmac-p256` tier. The production image links
the operator session (`AUTH_SESSION`), and accepts an operator key only with a
tag that this part's UDS made. The provisioning image writes that tag
([`../esp32-p4/architecture.md`](../esp32-p4/architecture.md#25-the-operator-session-bound-to-the-efuse-uds)):

1. **Bake the key** into the platform block of a provisioning image.
   `OPERATOR_PUBKEY` is the P-256 public key, X then Y, 128 hex digits:

   ```sh
   make esp32-build BOARD=esp32p4-poe PROVISION=1 \
     ESP_SDKCONFIG_EXTRA=boards/esp32p4-poe/sdkconfig.hil0 \
     SERIAL=<16-byte hex> OPERATOR_PUBKEY=<64-byte hex>
   ```

   Keep the overlay, here and in the production build, for as long as the part
   has flash encryption off: without it the board's `sdkconfig.defaults` turns
   it on, which burns eFuses. `SERIAL` and
   `ESP_IMAGE_KEY` are the ones the board already has, since the block holds
   the serial and the image key's pin.

2. **Write its `tfw_plat.bin` and app, and start it once.** They are
   `tfw_plat.bin` (`0x11000`) and `trusted-firmware.bin` (`0x20000`) of
   `build/esp32/esp32p4-poe-esp32p4-hmac-p256-prov/`. The console says
   `prov: operator key bound to this part's UDS`. A later start finds the tag
   and writes nothing. On a part with no UDS nothing is bound until
   `PROV_GENKEY` has burned one, which is an owner-only step (below).
3. **Write the production app** (`ota_0`, `0x20000`), from
   `build/esp32/esp32p4-poe-esp32p4-hmac-p256/`, and leave `tfw_plat` as it
   is: every build's own `tfw_plat.bin` has no tag, and a production image
   refuses an operator key without one.

A new operator key takes the same three steps. If power fails while the tag is
being written, the block can be left damaged, and the provisioning image leaves
a damaged block alone: write `tfw_plat.bin` again and start it again.

[The procedure](#the-procedure) below writes `tfw_plat` with a block that has
no tag, so on a part with an operator key take these three steps again after
it.

Bind the operator key before flash encryption is enabled: `tfw_plat` is an
`encrypted` partition, so from then on the part cannot read a plaintext block
written to it.

## What a build produces

From `make esp32-build BOARD=esp32p4-poe CRYPTO=none
ESP_SDKCONFIG_EXTRA=boards/esp32p4-poe/sdkconfig.hil0`, in
`build/esp32/esp32p4-poe-esp32p4-none/`:

| File | Written to | What it is |
|---|---|---|
| `idf/bootloader/bootloader.bin` | `0x2000` | the second-stage bootloader, layer 0 and the image key's slot in it |
| `idf/partition_table/partition-table.bin` | `0x10000` | `boards/esp32p4-poe/partitions.csv` (`CONFIG_PARTITION_TABLE_OFFSET`) |
| `tfw_plat.bin` | `0x11000` (`tfw_plat`) | the platform block: the image key's pin, platform-bake's neutral test serial unless `SERIAL=` is given (never a device's in this tree), and the operator key when `OPERATOR_PUBKEY=` is given |
| `trusted-firmware.bin` | `0x20000` (`ota_0`) | the app sealed with trailer v1 and the SUIT envelope and re-signed; `idf/trusted-firmware.bin` has no trailer and layer 0 refuses it |

The build's `sdkconfig` must have `CONFIG_SECURE_BOOT` and
`CONFIG_SECURE_FLASH_ENC_ENABLED` not set, which `sdkconfig.hil0` gives.

## The procedure

With esptool v5.6.0 and ESP-IDF v5.5.5, from the build directory,
`$ESP_PORT` being the board's USB serial port (check its USB id first):

1. **Before.** `espefuse summary`, and a read of the flash about to be
   written (the first `0xA2000` bytes), both kept outside the tree:

   ```sh
   espefuse --chip esp32p4 --port $ESP_PORT summary > efuse-before.txt
   esptool --chip esp32p4 --port $ESP_PORT read-flash 0x0 0xA2000 flash-before.bin
   ```

2. **Erase the data sectors**, `tfw_id`, `tfw_eeprom`, `otadata` and
   `tfw_auth` (`0x12000` to `0x16FFF`), so `otadata` boots `ota_0` and no
   stale EEPROM or `OTA_AUTH` record is left:

   ```sh
   esptool --chip esp32p4 --port $ESP_PORT erase-region 0x12000 0x5000
   ```

   On a board still on its factory image, run the same command on `tfw_floor`
   as well, address `0x17000`, length `0x2000`: factory bytes there read as two
   damaged copies of the anti-rollback floor, and layer 0 then refuses every
   image. Leave it on a board that already runs this firmware, because the erase
   puts the floor back to 0 ([`../ota/user.md`](../ota/user.md#the-esp32-floor)).

3. **Write the bootloader, table, `tfw_plat` and app**, in that order, one
   command; esptool prints `Hash of data verified.` after each of the four:

   ```sh
   esptool --chip esp32p4 --port $ESP_PORT write-flash \
     0x2000  idf/bootloader/bootloader.bin \
     0x10000 idf/partition_table/partition-table.bin \
     0x11000 tfw_plat.bin \
     0x20000 trusted-firmware.bin
   ```

4. **After.** `espefuse summary` again; it must differ from the first in no
   line, since `esptool write-flash` touches no eFuse:

   ```sh
   espefuse --chip esp32p4 --port $ESP_PORT summary > efuse-after.txt
   python3 <repo>/scripts/efuse_summary.py diff efuse-before.txt efuse-after.txt
   ```

   The diff reads the two files only: exit 0 and no output when no eFuse
   field differs (esptool's banner is not compared); otherwise it names each
   changed field, never printing a MAC, chip id or key value.

5. **Boot check.** One reset (EN through RTS, IO0 high; no serial break) and
   the console: `tfw-l0: app at 0x20000 verified, measurement …` and `boot:
   Loaded app from partition at offset 0x20000`.

The summaries and the flash read hold the part's MAC, chip id and key
blocks: they stay in the bench record outside the tree, and a document quotes
them only by hash or by "no line differs".

## Out of scope

- **eFuse burns** of any kind, and no `espefuse` command but `summary`.
- **Enabling secure boot v2 or flash encryption**: each burns eFuses,
  and so does the UDS the `hmac-p256` tier needs.
- **`erase-flash`**: only the regions in step 2 are erased.
- **Owner-only steps**: the eFuse work above and any step the bench record
  leaves to the owner. Putting a board back on its factory image is the
  bench record's "Restore", not this procedure.
