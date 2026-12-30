# Device provisioning — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

See [`architecture.md`](architecture.md) for component boundaries and trust
model, [`cli.md`](cli.md) for `tfwprov` usage, [`api.md`](api.md) for the wire
commands.

## The row's requirements on `main`

Row `device-provisioning` in [`../SPEC.md`](../SPEC.md), one requirement a
line, as `main` stands. A requirement on an open PR is unmet here until it
merges.

| # | Requirement | On `main` | Met by, or what is missing |
|---|---|---|---|
| R1 | A part is provisioned once: once the data zone is locked no tool changes it; an interrupted commit repeats key generation and UDS seeding | met | `sdk/go/cmd/tfwprov/steps.go` (`runCommit` refuses a locked data zone and skips a locked config zone; it and `plan` say that a new DeviceID key replaces an unfinished run's), held by `steps_test.go` (`TestRunCommitAgainOnAnUnfinishedPartMakesANewKey`, `TestRunCommitOnAnUnfinishedPartSaysTheKeyIsReplaced`, `TestPlanSaysAnUnfinishedCommitMakesANewKey`) and `record_test.go` (`TestCommitRecordedAfterAnInterruptedCommitRecordsTheSecondPoint`) beside it. On an eFuse-UDS part, `uds.go` (`runUDSCommit` refuses a part that holds a UDS and never sends the burn twice), held from the command line's `provision` by `uds_test.go` (`TestProvisionCommitRecordedCompletesOnAUDSPart`, `TestProvisionASecondCommitOnAUDSPartIsRefused`, `TestProvisionSendsAUDSPartTheDeviceIDSlot`). `tools/platform-bake/bake.c` (`already`, `refused`); the element's locks and the eFuse burn are irreversible |
| R2 | On a bench, never over the network | met | `src/proto/link_eth.c` (`tfw_link_admits` admits none of `0x70`–`0x75` or `0x7B` over Ethernet: the allow-list is `tfw_link_eth_allows`, `src/proto/link_eth.h`), pinned id by id in `test/unit/test_link_eth.c`; a jig image takes the commands over serial only |
| R3 | Provisioning commands are absent from every production image | met | file selection: `mk/firmware.mk` (`PROV_SRCS` only for `PROVISION=1`) and `src/core/commands.def` (the entries only under `TFW_FEATURE_PROVISION`), held by `scripts/prov-absent-check.py` over every image's object list, run by `make scripts-test` ([below](#the-production-image-check-scriptsprov-absent-checkpy)) |
| R4 | Fuses and lock bits, the secure element and the serial are set by independent tools | met | the ISP programmer (`avrdude`, the operator's; `boot-flash` writes no fuse but the `EESAVE` bit, and that only under `BOOT_FIRST_FLASH=1` (R7), `mk/arch/avr.mk`), `tfwprov --commit` (the element), `tfwprov --bake-eeprom` and `make platform-bake` (the serial); [`architecture.md`](architecture.md), component boundaries |
| R5 | None of those tools can undo another's step | met | each refuses to redo its own (R1). `tfwprov` sends no EEPROM write in any mode: `sdk/go/cmd/tfwprov/noeeprom_test.go` (`TestTfwprovNeverSendsAnEEPROMWrite`, ids from `src/core/commands.def`), and the application's `EEPROM_WRITE` refuses the platform block anyway (`src/caps/storage.c`, `sdk/go/commands.go`). The bake image links no element, crypto-provider, bus or provisioning unit: `scripts/prov-absent-check.py` over every board's `platform-bake-srcs`, under `make scripts-test`. No code on the part sets a fuse or lock bit, and `boot-flash` refuses a chip erase without EESAVE (R7) |
| R6 | The soft root's UDS sits in boot-section flash under lock bits, on the boards with a soft-root `tfw-boot`; the ATmega328P and ATmega32U4 are element tier only | met on the ATmega2560; the `stm32h573i-dk` has a lock check that has read no part yet, and its UDS is not placed; each other Cortex-M board is refused with its own reason, and the `nrf54l15-dk` soft row waits for a lock check (#1902) | `make boot-provision-uds` (`mk/boot.mk`) places the UDS: it puts `BOOT_PUBKEY` and 32 bytes from the bench host's random source into a private temporary copy of the release `tfw-boot`, has `boot-flash` write it and keeps nothing; `BOOT_SUPPORTED` in `mk/boot.mk` holds which boards have a soft root, and any other is refused. So is a board on which `make lock-check` could not show the UDS locked, with the reason its architecture file gives (`ARCH_LOCK_OPEN_REFUSED`): an AVR board whose profile names no `LB1` and `LB2` in `BOOT_LOCK_PROGRAMMED`, and each Cortex-M board (`CM_LOCK_NONE_WHY`; [`../security/fuses-and-lockbits.md`](../security/fuses-and-lockbits.md), "The protection, per Cortex-M board"). An architecture file that defines no reason is refused as well. Before the UDS is drawn the target reads the lock byte (`ARCH_LOCK_OPEN` in `mk/arch/avr.mk`) and writes nothing when `LB1` or `LB2` is programmed or the byte cannot be read, so a second run cannot replace a locked part's identity. `LB1` and `LB2` are bits 0 and 1 there, and a `BOOT_LOCK_PROGRAMMED` that puts them elsewhere is refused. A programmer reached over a network (`ISP_PORT=net:...`) is refused before the draw, and so is a run without `BENCH_PUBKEY`, the bench key's public half that `BOOT_PUBKEY` must not be. The byte values in avrdude's verification errors are masked. After the write the target reads the `EESAVE` fuse back and fails unless it is programmed. `scripts/test_boot_flash_uds.py` (`make scripts-test`), over a stand-in `avrdude`: the written image differs from the release only in the key and UDS slots, no command line, output or file holds the UDS, a private key, the bench key, a missing `BENCH_PUBKEY`, a network programmer, a locked part and an unreadable lock byte are refused with no write, a part left without `EESAVE` fails, and the last line names `make lock-check` with the programmer that wrote the part. The lock bits are the operator's last `avrdude` step ([`architecture.md`](architecture.md), data flow), and no tool sets them: the write cannot be undone without a chip erase. `make lock-check` (`mk/boot.mk`, `ARCH_LOCK_CHECK` in `mk/arch/avr.mk`) reads the lock byte back and refuses to call the part provisioned unless every bit of the profile's `BOOT_LOCK_PROGRAMMED` reads programmed, naming each that does not; a board whose profile names none is refused. `scripts/test_lock_check.py` (`make scripts-test`), literal lock bytes on the ATmega2560: `0x0C` and `0x00` pass, `0xFF` and the factory `0xCF` refused with the bits named, `0x1C` refused naming `BLB11 (bit 4)` alone, the ATtiny85 (no boot section, no expected value) refused before `avrdude` runs; the ATmega328P and ATmega32U4 by literal too, `0x0C` passing, `0xFF` refused, one bit short refused naming it. Every ATmega profile names `LB1 LB2 BLB11 BLB12` (`0x33`) from its data sheet's Lock Bit Byte table and Boot Loader Lock Bits section ([`../reference/README.md`](../reference/README.md), "Board sources"; [`../security/fuses-and-lockbits.md`](../security/fuses-and-lockbits.md), "The lock byte, per board"); `BLB0` stays unprogrammed because it guards the application section, which `tfw-boot` must read to verify and write to install an update. On the `stm32h573i-dk`, `make lock-check` (`ARCH_LOCK_CHECK` in `mk/arch/cortex-m.mk`, `CM_LOCK_PARTS` in the board's profile) passes only with the debug port closed and a signed record of this board and probe that shows `WRP1R_CUR` and `HDP1R_CUR` set (`LockCheckStm32h5`, over a stand-in `pyocd`; [`../security/fuses-and-lockbits.md`](../security/fuses-and-lockbits.md), "The STM32H573's lock check"). |
| R7 | EESAVE is programmed at the first boot flash | met | `make boot-flash BOOT_FIRST_FLASH=1` (`mk/arch/avr.mk`, `ARCH_BOOT_FIRST_FLASH`): it writes the profile's `BOOT_EESAVE_FUSE` with `BOOT_EESAVE_BIT` cleared and no other bit changed, worked out from the byte it read, reads it back, and refuses before the chip erase unless it holds. Without `BOOT_FIRST_FLASH=1` it refuses the erase while `EESAVE` is unprogrammed. `scripts/test_boot_flash_eesave.py` (`make scripts-test`), against a stand-in `avrdude` on every board whose profile names `EESAVE`: refused and nothing written; the one bit written, then the flash; a write that does not hold refused before the flash; an already programmed part flashed with no fuse write |
| R8 | The factory record is written together with it | met | the factory record is the board's state before its first write, the `FACTORY_*` lines `make board-restore` reads, not `tfwprov --record` (the provisioning record: the UEID and the DeviceID key, written at bake and commit). The same `BOOT_FIRST_FLASH=1` step reads every fuse byte, the lock byte, the EEPROM and the flash, and writes `build/records/factory-<board>-<UTC>.mk` with the two raw reads, before its one fuse write. `scripts/test_boot_flash_eesave.py` (`test_first_flash_writes_the_record_then_eesave_then_flashes`: every read before the fuse write, each byte in the record as read; `test_first_flash_refuses_when_eesave_does_not_hold`: the record stays) |

## Exported surface

Firmware (`src/caps/provision.c`, `src/caps/provision.h`, with one backend:
`src/caps/provision_atecc.c` on an element part, or `src/caps/provision_uds.c`
with `src/hal/esp32/prov_uds.c` and `src/hal/esp32/prov_bind.c` on an ESP32's
`hmac-p256` tier; compiled only when `TFW_FEATURE_PROVISION=1`). A tier whose
`PROV_BACKEND` is `none` (`mk/firmware.mk`; `CRYPTO=optiga`) has no
provisioning image, and make refuses `PROVISION=1` there:

```
tfw_status_t tfw_prov_cmd_info(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_prov_cmd_write_config(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_prov_cmd_lock(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_prov_cmd_genkey(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_prov_cmd_pubkey(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_prov_cmd_seed_uds(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_prov_cmd_write_pubkey(tfw_reader_t *r, tfw_writer_t *w);

/* The backend the handlers call, one file per part. */
tfw_status_t tfw_prov_info(uint8_t rev[4], uint8_t cfg[32], uint8_t lock[2]);
tfw_status_t tfw_prov_write_config(uint8_t block, const uint8_t data[32]);
tfw_status_t tfw_prov_lock(uint8_t zone, uint16_t crc);
tfw_status_t tfw_prov_genkey(uint8_t slot, uint8_t pub[64]);
tfw_status_t tfw_prov_pubkey(uint8_t slot, uint8_t pub[64]);
tfw_status_t tfw_prov_seed_uds(uint8_t slot);
tfw_status_t tfw_prov_write_pubkey(uint8_t slot, uint8_t half, const uint8_t coord[32],
                                   uint8_t back[64]);
```

Go SDK (`sdk/go/provision.go`, package `tfw`):

```go
func (d *Device) ProvInfo(ctx context.Context) (*ElementInfo, error)
func (d *Device) ProvWriteConfig(ctx context.Context, block uint8, data []byte) error
func (d *Device) ProvLock(ctx context.Context, zone uint8, summaryCRC uint16) error
func (d *Device) ProvGenKey(ctx context.Context, slot uint8) ([]byte, error)
func (d *Device) ProvPubKey(ctx context.Context, slot uint8) ([]byte, error)
func (d *Device) ProvSeedUDS(ctx context.Context, slot uint8) error
func (d *Device) ProvWritePubKey(ctx context.Context, slot uint8, key []byte) error

type ElementInfo struct {
	Revision     [4]byte
	Serial       [9]byte
	ConfigLocked bool
	DataLocked   bool
	ConfigBlock0 [32]byte
}

const (
	ZoneConfig uint8 = 0x00
	ZoneData   uint8 = 0x01
	SlotDeviceID uint8 = 0
	SlotUDS      uint8 = 1
	SlotImageSigning  uint8 = 2
	SlotSecureBootKey uint8 = 15
)
```

A separate surface touches no element and opens no port — it bakes the
platform-reserved EEPROM block into a `.eep` image before the device is ever
flashed (`sdk/go/platform.go`, package `tfw`):

```go
func BuildPlatformBlock(serial [SerialLen]byte, pubkeyHash [PubkeyHashLen]byte,
	operatorPubkey [OperatorPubkeyLen]byte) [PlatformBlockLen]byte
```

`SerialLen` (16), `PubkeyHashLen` (32), `OperatorPubkeyLen` (64) and
`PlatformBlockLen` (192) mirror
`include/tfw/boot.h`'s `TFW_BOOT_SERIAL_LEN`/`TFW_BOOT_MEASURE_LEN`/
`TFW_BOOT_OPERATOR_PUBKEY_LEN`/`TFW_BOOT_EE_BLOCK_LEN`. `operatorPubkey` is the
`AUTH_CHALLENGE`/`AUTH_RESPONSE` session's trust anchor — a P-256 point, X‖Y
— and is meaningful only on the element tier and on an ESP32 `hmac-p256` image
that links the session, which takes the key only once it is
[bound to the part's UDS](#on-an-efuse-uds-part); a soft-tier or `CRYPTO=none`
image never reads it, so the zero value is correct there. CLI:
`sdk/go/cmd/tfwprov --bake-eeprom` — writes a partial Intel HEX file
(`sdk/go/cmd/tfwprov/eeprom.go`) covering only the platform block's 192
addresses, which is what makes it safe: `avrdude -U eeprom:w:file:i` writes
only the addresses a hex file names and leaves the rest of the part's EEPROM
untouched.

**The programmer matters, not just the file.** The `.eep` file this tool
writes has been verified correct offline (byte-for-byte, against
`tfw_boot_platform_parse`'s own decode — see the test row below). ISP is the
supported route. `tfw-boot` exposes only PING, OTA and RESET
(`boot/boot_session.c`), and the application's `EEPROM_WRITE` refuses the
region unconditionally, so neither offers another one.

A stock serial bootloader is a bench route, and on the Mega 2560 its
verification is wrong, not its write. The factory STK500v2 bootloader writes
EEPROM at the address it is given and reads it from twice that address:
avrdude's eight-byte read page *j* returns the part's page *2j*. So
`avrdude -c wiring -p m2560 -D -U eeprom:w:platform.eep:i` writes the block
correctly and then reports a verification mismatch, and every avrdude EEPROM
read through this bootloader shows the block's even pages packed into the
first half, then `0xFF`, then whatever sits at twice the address. The
application's own `EEPROM_READ` reads the block back as written.

Do not trust avrdude's EEPROM verification through this bootloader, and do not
take a failed one as proof of a bad write. Check the block on the part: with
the application's `EEPROM_READ` (the software tier reads the reserved region;
an image that links the operator session gates the read behind it), or with the
bench bake image below, which writes the block from code running on the part
and checks it with the firmware's own parse. The bake image is the documented
route for a board without an ISP programmer. It does not depend on the
bootloader's EEPROM commands at all, and some stock bootloaders have none.

### The bench bake image (`make platform-bake`)

A separate AVR image that writes the `.eep` block from the inside, for a
development board that still runs its stock serial bootloader and has no ISP
programmer on it.

```sh
make platform-bake BOARD=<board> SERIAL=<hex> [PUBKEY_HASH=<hex>] [OPERATOR_PUBKEY=<hex>]
make platform-bake-flash BOARD=<board> SERIAL=<hex> [AVRDUDE_PORT=<dev>]
```

**Why it is not a hole.** It needs the ability to flash arbitrary code to the
part, and whoever has that already owns the part: they could flash any image
that writes any EEPROM. A production part runs `tfw-boot`, which accepts
signed images only, and the bake image is never signed with a vendor key — it
cannot run there. ISP remains the path for fuses and lock bits, which no code
on the part can set.

**One encoder.** `mk/platform-bake.mk` runs `tfwprov --bake-eeprom` with the
same flags, converts its Intel HEX to binary with the host's GNU `objcopy`
(Debian 13's `binutils-avr` 2.43.50 cannot read Intel HEX: `avr-objcopy -I
ihex` fails with "invalid operation"),
and turns the bytes into a C array (`build/platform-bake/<board>/gen/block.c`).
Nothing in the image or the build lays out the block a second time. A block of
any length but `TFW_BOOT_EE_BLOCK_LEN` fails to compile (the `_Static_assert` in the generated `block.c`, `mk/platform-bake.mk`).

**What it does, once per boot** (`tools/platform-bake/bake.c`,
`tfw_bake_run`):

1. Reads `[0x000, 0x0C0)` through `tfw_hal_nvm_read` — the view the
   firmware's `tfw_platform_id_init` and `tfw-boot` take.
2. A valid block equal to its own: `already`, nothing written.
3. A valid block that differs: `refused`, nothing written. A device that
   already has an identity keeps it; see `include/tfw/boot.h` on re-baking.
4. Anything else — blank, torn, a bad CRC, a layout this build does not know:
   writes the 192 bytes through `tfw_hal_eeprom_write`, reads them back, and
   checks them with the same `tfw_boot_platform_parse` the firmware uses:
   `baked` or `readback-failed`.

Then it prints `platform-bake board=<board> serial=<hex> result=<result>` at
the board's `TFW_UART_BAUD` and halts. It never writes outside the region.

**What it links.** `tools/platform-bake/main.c` and `bake.c`, the generated
block, `boot/boot_platform.c`, the firmware's CRC pair, and the HAL's sys,
early, EEPROM and UART files — compiled with the firmware's `FW_CFLAGS` and
linked with its `FW_LDFLAGS`, by reference. `make platform-bake-no-link-check`,
part of `make ci`, asks `mk/firmware.mk` for the object list of every board and
tier, with and without `PROVISION=1` (where the tier has a provisioning image)
and `ETH=1`, and fails if any bake object
is in one, or if `src/`, `boot/` or `include/` name the bake image. The
application's `EEPROM_WRITE` refusal of the region does not change.

CLI: `sdk/go/cmd/tfwprov` (binary `tfwprov`) — see [`cli.md`](cli.md).

### The production-image check (`scripts/prov-absent-check.py`)

R3 is a file-selection rule, and this check holds the build to it. It
compiles nothing and needs no toolchain. It asks make for the object list
each image links (`firmware-srcs`), the feature defines it compiles with
(`feature-defs`) and the boot image's list (`BOOT_SRCS`, read through
`--eval`).

It asks for every board under `boards/` and every tier the board builds,
first as the board defaults it. A board that names an Ethernet controller is
also asked with `ETH=0` and with `ETH=1`. Then come every extra row of
`firmware-matrix-list` and the example application (`test/app/example`) on
each board's first tier. Each of these is asked with `PROVISION=0`, and with
`PROVISION=1` too unless make's `provision-backend` answers `none`: such a tier
has no provisioning backend, and make refuses its `PROVISION=1`. A matrix row
that sets `PROVISION=1` itself ([below](#the-provisioning-images-size)) is a jig
image: it is asked once, as one, and its board's production images are asked as
before.

- A production image (`PROVISION=0`) links no provisioning unit:
  `src/caps/provision.c`, any `src/caps/provision_*.c` and any
  `src/hal/*/prov_*.c`. The match is by pattern, so a new backend is caught
  the day it is added. Nor does it compile with any `TFW_FEATURE_PROVISION`
  define.
- A jig image (`PROVISION=1`) of the same row links `src/caps/provision.c`
  and defines `TFW_FEATURE_PROVISION=1`. Otherwise the patterns no longer name
  what a jig links, and a pass would have checked nothing.
- No boot image links a provisioning unit, jig or not. Its list must hold
  `boot/boot_main.c`, or the probe read the wrong variable.

`scripts/test_prov_absent_check.py` runs the sweep on the tree under `make
scripts-test`, and so in `make test` and `make ci`. It also tests each rule on
literal lists, and it forces a production image to link the wire on make's
command line, to show that the sweep reads make and not a copy of it. Run it
alone with `python3 scripts/prov-absent-check.py`. `tfwsim` is not a
production image, and the check does not ask for it.

The bench bake image is not a production image either, and the same script
holds it to R5. It asks make for every board's bake list
(`platform-bake-srcs`) and fails if one links a provisioning unit or any of
`src/crypto/*/*.c`, `src/crypto/deviceid_*.c`, `src/hal/*/crypto_*.c`,
`src/*/*atecc*.c` and `src/hal/*/hal_bus.c`: a crypto tier's provider or the
element's driver, an architecture's own provider, other element code, and the
bus the element sits on. Each list must hold `tools/platform-bake/bake.c`, or
the probe read nothing.

### The provisioning image's size

The ATmega328P and the ATmega2560 each name their provisioning image as a row
(`atecc608a:PROVISION=1` in `BOARD_ROWS`, `boards/<board>/profile.mk`), so
`make firmware-matrix`, and with it `make build`, builds it and fails when it is
over the board's flash or RAM budget. On the ATmega328P the same check reads the
deepest stack path. `scripts/test_board_rows.py` holds both rows in the list.

| Image | Flash, bytes | RAM, bytes |
|---|---|---|
| `BOARD=atmega328p CRYPTO=atecc608a PROVISION=1` | 19 250 / 28 672 | 883 / 1 024 |
| `BOARD=atmega2560 CRYPTO=atecc608a PROVISION=1` | 31 310 / 65 536 | 1 199 / 2 048 |

Measured with avr-gcc 14.2.0. The ATmega2560's is the Ethernet image, that
board's default. The rows are not in a release: `make provenance` records each
board's tiers (`board-tiers`), never the matrix.

## Invariants

- **`ProvLock` refuses a zero summary CRC.** The element's own no-CRC lock form
  locks without checking the zone contents; a zero CRC is refused in both
  the ATECC backend's `tfw_prov_lock` (`TFW_ERR_BAD_ARGC`,
  `src/caps/provision_atecc.c`) and `Device.ProvLock`
  (`ArgRangeError`), so the check cannot be bypassed from either side of the
  wire.
- **`ProvWriteConfig` never touches blocks 0 or 1.** They hold the serial
  number, revision and OTP mode; the ATECC backend's `tfw_prov_write_config`
  returns `TFW_ERR_PROTECTED_REGION` for `block < 2`, so a broken template fails at the
  firmware boundary rather than as an opaque element execution error.
- **`ProvGenKey` and `ProvPubKey` are separate commands, not modes of one.**
  `ProvGenKey` replaces the DeviceID; `ProvPubKey` only recomputes the public
  point from the key already in the slot. This split is what makes
  `tfwprov --verify` safe to run against an already-provisioned part — no
  verify path can regenerate the identity it is checking.
- **`ProvSeedUDS` takes a slot and no key material.** The UDS comes
  from the element's RNG and crosses the I2C bus three times through MCU SRAM
  (Random returns it, Nonce sends it back to set TempKey, the Write carries it
  in the clear), never the serial link, so the host never sees it
  (`tfw_prov_seed_uds`, `src/caps/provision_atecc.c`); the SRAM copy is scrubbed with `memset` whether
  or not the write succeeded.
- **Both slot constants are fixed, not caller-supplied policy.** `ProvGenKey`
  and `ProvPubKey` reject any `slot != SlotDeviceID` (`TFW_ERR_RANGE`);
  `ProvSeedUDS` rejects any `slot != SlotUDS`. A template cannot redirect the
  DeviceID key or the UDS into a slot the rest of the firmware never reads
  from.
- **Locking is irreversible and the SDK does not pretend otherwise.** There is
  no `ProvUnlock`. Once `ConfigLocked` or `DataLocked` is true on a part, no
  call in this surface can change it.

### The `--commit` sequence

`provision` in `sdk/go/cmd/tfwprov/main.go` sends `PROV_INFO` first and lets
the answer choose the tier: an element's state selects the steps below,
`TFW_ERR_UNSUPPORTED` the [eFuse-UDS steps](#on-an-efuse-uds-part), and any
other error ends the run. Only the UDS backend answers `PROV_INFO` with
`TFW_ERR_UNSUPPORTED`: an element's execution error there is `TFW_ERR_CRYPTO`
(`tfw_prov_info`, `src/caps/provision_atecc.c`), so a failing element is never
taken for an eFuse-UDS part. `--config` is checked there, before any further
frame: its absence is refused on the element tier, its presence on the other.

On a secure element, `runCommit` in `sdk/go/cmd/tfwprov/steps.go` performs, in
this order — the only
order the element accepts, since slot writes require a locked config zone and
the data zone cannot lock before the config zone does:

1. write each template config block (`ProvWriteConfig`)
2. lock the config zone (`ProvLock`, `ZoneConfig`) — **irreversible**
3. generate the DeviceID key in the element (`ProvGenKey`, `SlotDeviceID`)
4. seed the UDS from the element's TRNG (`ProvSeedUDS`, `SlotUDS`)
5. lock the data zone (`ProvLock`, `ZoneData`) — **irreversible**

If the config zone is already locked, steps 1–2 are skipped and steps 3–5 run:
a new DeviceID key replaces any key an unfinished run made, and a point that
run printed is no longer the part's. `runCommit` says so before it sends
anything; it cannot tell whether an earlier run made a key or seeded the UDS.
The record is joined only after step 5, so it never holds the replaced point.
If the data zone
is already locked, `runCommit` refuses outright: the part cannot be
reconfigured.

#### On an eFuse-UDS part

`runUDSCommit` in `sdk/go/cmd/tfwprov/uds.go` performs, against
`src/caps/provision_uds.c`:

1. with `--record`, check that the record exists and holds no point
2. read the part's state (`ProvPubKey`, `SlotDeviceID`). `NOT_PROVISIONED`
   continues; a point refuses the part as already provisioned; anything else
   ends the run with nothing burned
3. burn the UDS (`ProvGenKey`, `SlotDeviceID`) — **irreversible**. The part
   draws the UDS, burns it, binds the operator key in its platform block to
   the UDS and answers the DeviceID point. A bind that fails is the command's
   answer, though the burn stands: step 4 then reads the point, and the
   provisioning image binds again at its next start
   (`tfw_prov_uds_bind_operator`, `src/caps/provision_uds.c`)
4. if step 3 answered no P-256 point, read the state once more. A point is the
   commit's result; `NOT_PROVISIONED` fails with the burn's error; anything
   else fails with the state unknown, and names `--dry-run`
5. with `--record`, join the point

`PROV_GENKEY` is sent at most once in a run, whatever its answer: a burn can
take and its reply still be lost. `--verify --record` joins the point of a part
whose commit ended in the unknown state. `--dry-run` (`udsPlan`) and `--verify`
(`runUDSVerify`) send `PROV_INFO` and `PROV_PUBKEY` only. Both tiers are sent
the same slot argument, `SlotDeviceID`.

An eFuse UDS block that is not both read-protected and write-protected gives no
DeviceID point: `PROV_PUBKEY` answers `TFW_ERR_CRYPTO` (`tfw_prov_uds_hmac`,
`src/hal/esp32/prov_uds.c`), so every mode ends with an error, and a second
burn is still refused.

#### The serial and the operator key

The device serial is baked into a `.eep` image
BEFORE the device is ever flashed, by `tfwprov --bake-eeprom`
(`sdk/go/cmd/tfwprov/eeprom.go`, `sdk/go/platform.go`) — never over the wire.
`sdk/go/commands.go`'s `EEPROMWrite` refuses every address below
`EEPROMReservedEnd` (`0x140`) unconditionally, and the firmware's refusal has
no provisioning exemption: a narrower hole is still a hole. `--bake-eeprom` opens no serial port and needs no
`TFW_FEATURE_PROVISION` image; it is a pure file operation, run once, before
any of the fuse/flash/`tfwprov --commit` steps below. See
[`cli.md`](cli.md) and [`user.md`](user.md) for where it fits in the
sequence.

The same `--bake-eeprom` step also bakes the `AUTH_CHALLENGE`/
`AUTH_RESPONSE` operator public key (`--operator-pubkey`) into the
same block, for the same reason: the reserved-region write refusal is
absolute, so this is the only place either value can be set, and one bake
step doing both keeps `tfwprov`'s pre-flash sequence a single operation.

## Error semantics

| Status | Meaning here | Raised by |
|---|---|---|
| `TFW_ERR_NACK` (10) | the element did not answer the wake | every ATECC backend `tfw_prov_*` (`src/caps/provision_atecc.c`) on `tfw_atecc_wake()` failure — not reported as "no element," since a miswired or overclocked bus is indistinguishable from an absent part |
| `TFW_ERR_RANGE` (11) | a block index, zone id, or slot id outside the permitted set | the ATECC backend: `tfw_prov_write_config` (block ≥ 4), `tfw_prov_lock` (unknown zone), `tfw_prov_genkey`/`tfw_prov_pubkey` (slot ≠ `SlotDeviceID`), `tfw_prov_seed_uds` (slot ≠ `SlotUDS`), `tfw_prov_write_pubkey` (slot not 2 or 15, half > 1). The UDS backend: `tfw_prov_genkey`/`tfw_prov_pubkey` (slot ≠ `SlotDeviceID`) |
| `TFW_ERR_BAD_ARGC` (5) | wrong payload length, or a zero summary CRC | `tfw_prov_cmd_write_config` (no data), `tfw_prov_lock` (CRC == 0, ATECC backend), `tfw_prov_cmd_write_pubkey` (not 34 bytes) |
| `TFW_ERR_BAD_STATE` (19) | a data-zone write before the config zone is locked | `tfw_prov_write_pubkey` (ATECC backend) |
| `TFW_ERR_PROTECTED_REGION` (16) | write targets config block 0 or 1, or a slot whose SlotLocked bit is clear; on the UDS backend, a second burn | the ATECC backend: `tfw_prov_write_config`, `tfw_prov_write_pubkey`. The UDS backend: `tfw_prov_genkey` on a part that holds a UDS |
| `TFW_ERR_UNSUPPORTED` (7) | an element command on the UDS backend, which has no element; in answer to `PROV_INFO` it means that tier only, and is how `tfwprov` knows it, not a failure. In answer to any other command on an element, the element's execution error: a precondition is not met, such as a locked zone | `src/caps/provision_uds.c`: `tfw_prov_info`, `tfw_prov_write_config`, `tfw_prov_lock`, `tfw_prov_seed_uds`, `tfw_prov_write_pubkey`. The element's status `0x0F` in `src/crypto/atecc608a/atecc.c`, through every ATECC backend `tfw_prov_*` but `tfw_prov_info` |
| `TFW_ERR_CRYPTO` (14) | the element or the eFuse key failed the operation | the ATECC backend: `tfw_prov_info` on the element's execution error, and any command on an ECC fault or a failed self-test. The UDS backend: a burn that failed or did not leave a protected key, and `tfw_prov_genkey`/`tfw_prov_pubkey` when the key block is not read- and write-protected |
| `TFW_ERR_BUSY` (8) | the noise source's ADC is held by another driver; nothing was burned | the UDS backend: `tfw_prov_genkey` (`tfw_prov_uds_random`, `src/hal/esp32/prov_uds.c`) |
| `TFW_ERR_NO_SLOT` (12) | the part has no unused eFuse key block; nothing was burned | the UDS backend: `tfw_prov_genkey` (`tfw_prov_uds_burn`, `src/hal/esp32/prov_uds.c`) |
| `TFW_ERR_UNKNOWN_CMD` (4) | production image — no provisioning handler compiled in | any `0x70`–`0x75` or `0x7B` command against a device built with `TFW_FEATURE_PROVISION=0` |
| `TFW_ERR_NOT_PROVISIONED` (15) | the part holds no UDS | the UDS backend: `tfw_prov_pubkey` on an empty part, the one answer after which `tfwprov --commit` burns. On an element, not raised by this package but by the attestation path, when steps 4–5 of `--commit` never completed — see `docs/security/threat-model.md` |

On the Go side, a short or malformed reply is `*ShortReplyError` (e.g.
`ProvInfo` needs 38 bytes: 4 revision + 32 config block 0 + 2 lock bytes), and
an out-of-range caller argument is `*ArgRangeError` — both raised before any
frame is sent where the check does not require the device.

## Configuration

- **Build-time gate:** `TFW_FEATURE_PROVISION` (`include/tfw/config.h`), default
  `0`. Set to `1` via `mk/firmware.mk`'s `PROV_DEFS` or `mk/host.mk`'s equivalent
  flag only for a provisioning-jig image; a fielded image must never carry it.
- **Template**, for a secure-element part only: a `key = value` file (not
  YAML — see
  [`architecture.md`](architecture.md) for why), parsed by
  `sdk/go/cmd/tfwprov/template.go`. Required: at least one `block<N>` (32 bytes
  hex, N is 2 or 3), and `config_lock_crc` and `data_lock_crc` (both non-zero).
  `name` is optional. See
  [`api.md`](api.md) for the format and `sdk/go/templates/atecc608a-dice.conf`
  for the shipped example.

## The ATECC608C (MIKROE-6774 Click board)

The element the boards take is the ATECC608C-TFLXTLS on MikroE's ECC608 Trust
Click (MIKROE-6774). The build identifier stays `atecc608a`: the 608C runs the
same command set, opcodes, packet format, counters and wake timing as the 608A
(AN5078, DS00005078; the 608A-to-608B guide, DS40002237A). The driver changes
for the 608C are the I2C address, which is now board-profile data, and the
execution times, now one table in `src/crypto/atecc608a/atecc.h`.

| Fact | Value | Source |
|---|---|---|
| Part at the element address | ATECC608C-TFLXTLS, revision `00 00 60 05` | schematic v100 (U3); AN5078 |
| I2C address as shipped | `0x36`, changeable once by `UpdateExtra` | DS40002515B §3.1 |
| Other parts on the Click | ATECC608C-TNGTLS at `0x35`, ECC608-TMNGTLS at `0x38`, same bus | schematic v100 (U2, U4) |
| State as shipped | pre-provisioned (TrustFLEX): config and data zones locked, slot policies set by Microchip | DS40002515B page 1 and §3 |
| Supply / I/O | 2.0–5.5 V supply, 1.8–5.5 V I/O | DS40002515B page 1 |
| VCC select | JP1 "VCC SEL", 3V3 or 5V; set to 5V for the AVRs. The schematic does not show the shipped position | schematic v100 |
| Pull-ups | R5, R6, 4.7 kΩ to the Click's VCC | schematic v100 |
| Pins | mikroBUS SDA and SCL; Nano A4/A5, Mega D20/D21 by flying lead | schematic v100; `boards/*/board_profile.h` |
| Bus speed | 100 kHz in the profiles; the part is rated to 1 MHz, but the wake pulse needs ≤ 100 kHz | DS40002515B table 10-3 |
| KDF details, clock divider | under NDA; not used and not guessed. Execution times assume the 608A's default divider | — |

Sources:
[DS40002515B](https://ww1.microchip.com/downloads/aemDocuments/documents/SCBU/ProductDocuments/DataSheets/ATECC608C-TFLXTLS-CryptoAuthentication-Data-Sheet-DS40002515.pdf),
[DS40002513](https://ww1.microchip.com/downloads/aemDocuments/documents/SCBU/ProductDocuments/DataSheets/ATECC608C-CryptoAuthentication-Summary-Data-Sheet-DS40002513.pdf),
[AN5078, DS00005078](https://ww1.microchip.com/downloads/aemDocuments/documents/SCBU/ApplicationNotes/ApplicationNotes/AN5078-ATECC608B-to-ATECC608C-Migration-Guide-DS00005078.pdf),
[DS40002237A](https://ww1.microchip.com/downloads/en/Appnotes/Migrating-from-the-ATECC608A-to-the-ATECC608B-DS40002237A.pdf),
[ECC608 Trust Click schematic v100](https://download.mikroe.com/documents/add-on-boards/click/ecc608-trust-click/ecc608-trust-click-schematic.pdf).

### The slot map

The map is decided, option (a1) of
[the slot-map ADR](adr-trustflex-608c-slot-map.md#decision), and it is not built
yet. The `--commit` sequence above assumes a blank part. The TFLXTLS is not
blank: its zones are locked, so `tfwprov --commit` refuses it. Its slot policies
(DS40002515B §3.2.3) do not match the slots a blank part takes:

- Slot 0 holds a permanent primary key that Microchip generated. It signs
  external messages, so it can serve as the DeviceID, but `ProvGenKey` cannot
  replace it.
- Slot 1, where `SlotUDS` points, is an internal-sign private key, not a secret,
  so the CDI HMAC fails. The element tier therefore answers `NOT_PROVISIONED`.
- Slot 6, the I/O protection key's, takes a 32-byte secret in a clear write until
  it is slot-locked, unless Microchip fixed it at manufacture. The firmware uses
  no command whose output that key protects. Slot 5 takes a secret only in an
  encrypted write, which needs GenDig, and the driver does not implement it.
- The secure-boot public key belongs in slot 15, not slot 2.

| Role | ATmega328P and ATmega2560, which carry the part | Every other board |
|---|---|---|
| DeviceID | slot 0, as shipped | slot 0 |
| UDS | slot 6, seeded, checked, then slot-locked | slot 1 |
| Image-signing public key | slot 15, written, checked, then slot-locked | slot 2 |
| Boot counter | counter 0 | counter 0 |

The slot numbers become board-profile data. `SlotUDS` and `SlotImageSigning`
keep their values in `sdk/go/provision.go`, which gains a constant for slot 6.
The wire is extended only, in the provisioning image:

| Id | Role | Request and reply |
|---|---|---|
| `0x7D` | slot lock: locks the board's UDS slot or image slot, for good | begins `[slot:1]`; the rest is open |
| `0x7E` | configuration read: one of the zone's four 32-byte blocks; writes nothing | `[block:1]`, 0 to 3; 32 bytes |

`PROV_SEED_UDS` is to accept its own board's UDS slot. `PROV_WRITE_PUBKEY`
already accepts slot 15.

`tfwprov`'s plan for the part reads the whole configuration zone first and
stops, before any write, when slot 6 or 15 cannot be written, when either is
slot-locked already, or when slot 0 is tied to the persistent latch. It then:

1. reads slot 0's public point for the record
2. seeds the UDS into slot 6
3. writes the image-signing key into slot 15 and reads it back
4. checks an HMAC keyed by slot 6 and a stored-mode Verify on slot 15, both
   before any lock
5. locks slot 6 — **irreversible**
6. locks slot 15 — **irreversible**

Not built yet, in the order of [the plan](../plans/1895.md), which also holds
the choices still open to the owner:

- the slot numbers as board data: `src/crypto/atecc608a/atecc.h` and
  `boot/verify/verify_atecc608a.c` name slots 0, 1 and 2 for every board, and
  `PROV_SEED_UDS` refuses slot 6 with `TFW_ERR_RANGE`
- the two commands: every image answers `TFW_ERR_UNKNOWN_CMD` to `0x7D` and
  `0x7E`
- the plan in `tfwprov`: its `--dry-run`, `--commit` and `--verify` know a blank
  part's slots only
- the bench read of a real part's configuration zone, with no write. It answers
  whether slots 6 and 15 can be written and whether slot 0 is latched; that slot
  6 keys an HMAC and that Verify accepts slot 15 are
  [open bench questions](adr-trustflex-608c-slot-map.md#open-questions-for-the-owner)
  too, answered by the checks before the locks
- the slot locks of one real part and its enrolment, `make hw-enroll`, held
  until the version 1 release candidate

## Test strategy

| Tier | Location | Covers |
|---|---|---|
| Firmware unit | `test/unit/test_provision.c`, linked against `test/model/atecc608a.c` | every handler against a software model of the element — block refusal, CRC-required lock, slot range checks, out-of-order lock, seeding never exposing key material |
| Firmware unit | `test/unit/test_provision_uds.c`, over a mock part | the eFuse-UDS backend: the DeviceID point, its read-back with no burn, no reply that carries the UDS, a failed burn, no free key block, the slot range, the operator key's bind |
| Firmware unit | `test/unit/test_efuse_sim_uds.c`, over a simulated eFuse | `src/hal/esp32/prov_uds.c`: one burn that leaves the key read- and write-protected, a second burn refused, no free key block, and a UDS that software can read or rewrite giving no point |
| Go unit | `sdk/go/provision_test.go` | `ProvInfo` payload decoding (both lock-byte polarities, truncated/missing-lock-byte replies, a production image's `StatusErrUnknownCmd`), `ProvLock`'s zero-CRC refusal, `ProvWriteConfig`'s size check |
| Go unit | `sdk/go/cmd/tfwprov/writepubkey_test.go` | `--write-pubkey`'s key file: raw X‖Y and PEM `PUBLIC KEY` taken, and each other content refused by name (short, off-curve, private key, other PEM type, two keys, bad DER, Ed25519, P-384); every other mode's flag refused before the port opens; X then Y sent, a read-back that differs and an element refusal reported |
| Simulator / tfwsim | `sdk/go/cmd/tfwprov/e2e_writepubkey_test.go` | `--write-pubkey`'s path against `tfwsim-prov`: `BAD_STATE` with the config open; after the config lock a PEM then a raw key read back as written into slot 2; a slot-locked slot 15 `PROTECTED_REGION`; the DeviceID slot `RANGE` |
| Go unit | `sdk/go/platform_test.go` | `BuildPlatformBlock`'s layout, CRC coverage and tamper detection |
| Firmware unit (cross-language) | `test/unit/boot/test_boot_platform.c`'s `test_a_baked_eeprom_image_is_decoded_correctly` | a LITERAL byte-for-byte capture of what `tfwprov --bake-eeprom` actually wrote, decoded by `tfw_boot_platform_parse` — the two implementations of one layout checked against each other's output, not just against themselves |
| Firmware unit (bake image) | `test/unit/test_platform_bake.c`, linked against the mock HAL | the bench bake image's decision on a LITERAL `tfwprov --bake-eeprom` block — blank and torn regions baked with exactly 192 bytes and nothing past them, an equal block `already` with nothing written, a different valid block `refused` and left alone, a stuck cell `readback-failed`, an invalid carried block never written, the exact result line |
| Build (object lists) | `scripts/test_prov_absent_check.py`, under `make scripts-test` | no production image of any board, tier, Ethernet variant, matrix row or the example application links a provisioning unit or defines `TFW_FEATURE_PROVISION`; every jig image does; no boot image links one; each rule on literal lists, and a production image forced on make's command line to link the wire fails |
| Build (object lists) | the same script, `check_bake` | no board's bench bake image links a provisioning, element, crypto-provider or element-bus unit (R5); a bake list forced on make's command line to link the element's driver fails |
| Go unit (wire) | `sdk/go/cmd/tfwprov/uds_test.go`, over a fake that answers as `src/caps/provision_uds.c` does | the eFuse-UDS steps, and `provision` on such a part: a commit that records the point and names the tier, a second commit refused with no burn, `--dry-run` and `--verify` that only read, a failed burn and a lost reply, `SlotDeviceID` in every frame, `--config` refused here and required on an element with no further frame, and the `PROVISION=1` hint kept for every other `PROV_INFO` error |
| Go unit (wire) | `sdk/go/cmd/tfwprov/noeeprom_test.go` | every `tfwprov` wire mode (`provision`: `--dry-run`, `--verify`, `--commit` on a blank, config-locked and locked element, `--commit` refused at each step, and the three modes on an eFuse-UDS part that is empty, provisioned, fails the burn or loses its reply) sends no frame whose id `src/core/commands.def` gates on `TFW_FEATURE_EEPROM` other than a read (R5); the same recorder, sent an `EEPROM_WRITE`, flags it |
| Build (ISP recipe) | `scripts/test_boot_flash_eesave.py`, under `make scripts-test` | `make boot-flash` run for real against a stand-in `avrdude` that holds a part's fuse bytes, with the EESAVE fuse, bit and part asked of each board's profile: the refusal, the first boot flash (factory record, then the one bit, then the flash, R7 and R8), a fuse write that does not hold, an already programmed part, and `BOOT_FIRST_FLASH=1` with `BOOT_EEPROM_RESTORE=1` refused |
| Build (lock read-back) | `scripts/test_lock_check.py`, under `make scripts-test` | `make lock-check` run for real against the same stand-in `avrdude`, with literal lock bytes against the ATmega2560's `BOOT_LOCK_PROGRAMMED`: the operator's `0x0C` and `0x00` pass; `0xFF`, the factory `0xCF` and one bit short (`0x1C`) refused with each unprogrammed bit named; an unreadable lock byte refused; a board whose profile names no bit (the ATtiny85) refused before `avrdude` runs; no call writes. The ATmega328P and ATmega32U4 by literal against their own profiles: `0x0C` passes, `0xFF` refused, one bit short (`0x2C`, `0x0D`) refused naming that bit. The `stm32h573i-dk` against a stand-in `pyocd`, with RM0481's values as literals: an open debug port refused with each open part named, a closed one passing only on the signed record of this board and probe, an unreadable or odd value refused, no call writes. Each other Cortex-M board and each ESP32 board refused with its own reason and no probe call, also when the command line or the environment empties the reason; an architecture file that defines no reason refused (R6) |
| Simulator / tfwsim | `sdk/go/cmd/tfwctl/e2e_firmware_test.go` (`TestFirmwareEEPROM`) | wire-level EEPROM reserved-region enforcement (`tfwctl eeprom-write` refused at `0x000`, at `0x0C0`, the old end, and across `0x13F`, the reserved region's last byte; written and read back at `0x180`) exercised against the real firmware build, not a model |
| Integration (simavr) | `test/integration/simavr/boot_harness.c`'s `test_signed_image_boots` | a serial baked into the emulated EEPROM reaches `ATTEST`'s `DeviceID` over the real wire, through `tfw_platform_id_init`, on the real compiled application — end to end, not mocked |

There is no `integration-test-provision` target: provisioning's
cross-implementation coverage runs through the simulator suite above.

## Observability

`tfwprov` is the only operator-facing signal. Before `--dry-run`, `--verify` or
`--commit` runs it prints the tier and, on an element, its revision, serial and
lock state (`report`). It prints each `--commit` step and the resulting
DeviceID public key as it executes (`runCommit`, `runUDSCommit`); when a burn's
reply is not a point, it prints that reply and what the part then read as.
`--record <file>` writes the provisioning record as JSON (the
EAT `ueid` from `--bake-eeprom`, the DeviceID point joined by `--commit` or
`--verify`); stdout is the rest of the record, per
[`architecture.md`](architecture.md)'s trust-boundary note that the record,
not the device, is the authority.
