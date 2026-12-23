# OTA

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

SPEC row `ota` (in progress), issue [#618](../../../../issues/618).

Signed over-the-air updates of the whole image, firmware and application
together: A/B where the flash holds two slots, one internal slot with its backup
in an external store where it does not, one trial boot that rolls back by itself
unless the control plane confirms it, and an anti-rollback floor. This page is
the row's design in one place. It decides nothing. Every decision it cites is in
the [ADR](adr-ota-image-format-and-trust.md) or [architecture.md](architecture.md),
and the code that meets each requirement is listed in
[engineering.md](engineering.md), "The row on main".

| Document | What it holds |
|---|---|
| [`adr-ota-image-format-and-trust.md`](adr-ota-image-format-and-trust.md) | Decisions 1 to 13: image format, trailer v1 with the board id, the SUIT-subset manifest, what boot verifies, anti-rollback, transports, slot layout, wire commands, the state machine, keys, frameworks first, the i.MX 95 M7, the `sdk/go` helper; the seams; the open questions |
| [`architecture.md`](architecture.md) | Ownership, data flow, the arch classes, the device state machine per part, the manifest gate, the stager, tfw-boot's copy, the 328P and 32U4 fallback, the round under simavr |
| [`engineering.md`](engineering.md) | Each requirement met or unmet on main, with its file; files, gating by object list, tests, sizes |
| [`api.md`](api.md) | The wire commands `0x68` to `0x6F`, the row key's authorization, the ESP32 session, `sdk/go` |
| [`user.md`](user.md) | Seal, stage, activate, and what the next reset does |

## Standards

Implemented precisely, nothing designed in their place (handbook
`documentation.md` §9). Each is on file in [`../reference/`](../reference/README.md).

| Part | Standard | On file |
|---|---|---|
| The manifest | SUIT manifest, the subset in ADR decision 3 | `draft-ietf-suit-manifest-37.txt` (pinned -37) |
| The manifest's algorithms | `suit-sha256-es256-ecdh-a128ctr`, authentication half | `draft-ietf-suit-mti-23.txt` (pinned -23) |
| The manifest's and the authorization's signature | `COSE_Sign1`, detached payload; ES256; SHA-256 identifier | `rfc9052.txt`, `rfc9053.txt`, `rfc9054.txt` |
| The manifest's encoding | CBOR | `rfc8949.txt` |
| The image measurement | SHA-256 | `NIST.FIPS.180-4.pdf` |
| The rollback counter | `suit-manifest-sequence-number` (§8.4.2), equal to the trailer's `image_version`, the one security version boot compares (ADR decision 5) | `draft-ietf-suit-manifest-37.txt` |
| The measurement the control plane appraises before it confirms | TCG DICE, Layer 0 CDI over H(code) | listed, not copied (TCG licence) |

No standard covers the image container of a raw AVR flash image, so trailer v1
(ADR decision 2) is ours. Where a platform has a framework, the framework's own
format is composed instead (ADR decision 11): MCUboot's on the Cortex-M33 under
TF-M, ESP-IDF's app image on the ESP32-P4, AHAB's container on the i.MX 95 M7.
The CoRIM is not ours: go-xkms encodes and signs it and appraises `FWHash`
against it, and keeps it in its reference-values store, which go-quicbaas
re-exports. The device never parses one.

## Slot layout per board class

From each board's `profile.mk` (`FLASH_TOTAL`, `FLASH_BUDGET`), the boot
rows in `mk/boot.mk` (`BOOT_SUPPORTED`) and ADR decision 7.

| Board | Flash | Layout | State on main |
|---|---|---|---|
| ATtiny85 | 8 KB, no boot section | none: no secure boot, so no verified update | the one board without OTA (ADR open question 3) |
| ATmega328P | 32 KB, 4 KB boot, 28 672 B application budget (the region below tfw-boot; the element tier builds `ETH=1` within it) | one internal slot; no boot-time rollback (option (a), [architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)): a failed trial ends in recovery and needs a reflash | the store row, without the `PREV` restore, is not in `BOOT_SUPPORTED`: it overflows its 4096-byte boot section (`make bootloader-candidate`, [architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)) |
| ATmega2560 | 256 KB, 8 KB boot | A/B by swap-move: 64 KB slots (`TFW_SWAP_SLOT_LEN`), primary at `0x00000`, secondary at `0x10100` (`TFW_SWAP_SECONDARY_BASE`), progress journalled at EEPROM `0x0E0`–`0x0E9` (`TFW_SWAP_RECORD_ADDR`) | runs on the `BOOT_OTA=1` and `BOOT_STORE=1` rows ([architecture.md](architecture.md#atmega2560-ab-by-swap-move)) |
| ATmega32U4 | 32 KB, 4 KB boot, 14 336 B budget | as the 328P | written, not run: the `PREV` restore is not on a `BOOT_SUPPORTED` row (it overflows its 4 096-byte boot section); the W5100 is named in the build (`ETH_CHIP ?= w5100`); the `ETH=1` stager does not fit the 14 336-byte budget ([engineering.md](engineering.md#the-32u4-measured)) |
| ESP32-P4, esp32-qemu | 16 MB | ESP-IDF's `ota_0`/`ota_1`, `otadata` and app rollback, composed | runs (#48) |
| Cortex-M33 under TF-M | per part | MCUboot's primary and secondary, written through PSA Firmware Update, composed | not started (ADR open question 9) |
| Cortex-M on tfw-boot (mps2-an505) | per part | A/B: the part's bank swap, swap-move otherwise; geometry is boot-HAL data | runs under QEMU (`sdk/go/cmd/tfwctl/ota_ab_qemu_test.go`, CI) |
| Cortex-M on tfw-boot (mps2-an500) | per part | the store row and the A/B row (`BOOT_SUPPORTED`); no `BOOT_OTA=1` row | rows in `BOOT_SUPPORTED` |
| STM32H573I-DK on tfw-boot | 2 MB | the base row only (`BOOT_SUPPORTED`): no store, no A/B, no OTA in boot | no OTA row |
| i.MX 95 M7 (frdm-imx95-m7) | 256 KiB ITCM | AHAB, pending #15 (ADR decision 12) | not started |

## The update sequence

Over the commands on main (`src/core/commands.def`, [api.md](api.md)):

1. go-trusted-platform reads `APP_INFO` (`0x06`) and `OTA_INFO` (`0x6C`).
2. It streams the sealed image with `OTA_BEGIN` (`0x68`, the total length),
   `OTA_DATA` (`0x69`) and `OTA_END` (`0x6A`), polling `OTA_STATUS` (`0x6B`).
   The stream is the image, a little-endian u16 length and the SUIT envelope,
   then trailer v1. On AVR the application stages
   it in the external store (#75); this leg also runs over TCP.
3. It sends `OTA_AUTH` (`0x6F`), the row key's 64-byte ES256 signature over
   the action, the measurement and the version, then `OTA_ACTIVATE` (`0x6D`).
   On the ATmega2560's element tier the application checks the manifest there,
   before it writes the authorization. This leg runs over serial or TCP;
   the `OTA_AUTH` holds only on the connection it
   came on (`tfw_link_new_conn`), so the `OTA_ACTIVATE` it authorizes goes on
   the same one.
4. At the next reset tfw-boot checks the activate authorization, the trailer's
   board id, the image signature and the floor, copies or swaps the image in,
   arms the watchdog and boots it once on trial. The application calls
   `tfw_app_after_update`.
5. The control plane attests the device within the trial timeout
   (`TFW_OTA_TRIAL_TIMEOUT_S`, 60 s on every board) and appraises `FWHash`
   through go-quicbaas. If the appraisal passes it sends `OTA_AUTH` and
   `OTA_CONFIRM` (`0x6E`). The application writes the confirm request,
   `TFW_BOOT_CONFIRM_LEN` (75) bytes at EEPROM `0x0EA`–`0x134` on the 2560.
6. At the next reset tfw-boot verifies the confirm request's signature (#231),
   advances the floor to the image's version and settles `GOOD`.

## When rollback happens

ADR decision 9; [architecture.md](architecture.md), "Device state machine".

- A reset in `TRIAL` without a confirm request whose signature verifies: the
  watchdog, the per-board deadline, a crash, or a power cut.
- `init` fails, or `tfw_app_after_update` refuses, during the trial. Either
  ends the trial at once by the same reset.
- An image refused after the swap: board id, signature or floor.

A rolled-back image is never copied back in, and its `MARK` is cleared.
Recovery is another OTA round. An activation signed for another measurement, or
an image below the floor, is not taken, so nothing rolls back.

## Where the anti-rollback floor lives

ADR decision 5. It advances only at settle, never on a trial boot.

| Tier | Counter |
|---|---|
| AVR element (ATECC608C), every shipped AVR board | the element's monotonic counter 0, `TFW_ATECC_COUNTER_BOOT` |
| AVR soft | `rollback_floor`, 4 bytes at platform-block offset 40 (`0x028`–`0x02B`, `TFW_BOOT_EE_O_ROLLBACK_FLOOR`), inside tfw-boot's `[0x000, 0x140)` ([../secure-boot/api.md](../secure-boot/api.md#reserved-eeprom)); it holds against a replayed image, not against code on the device |
| ESP32 (ESP32-P4 board, QEMU) | layer 0's software floor: a two-copy record in the `tfw_floor` partition, read by layer 0 and the application (`boot/hal/esp32/l0_floor.c`, `src/hal/esp32/hal_ota.c`), written only by layer 0 after it verifies a confirm (`boot/hal/esp32/l0_floor_store.c`, `boot/hal/esp32/boot_l0.c`); it holds against a remote downgrade, not against someone who can write the flash ([user.md](user.md#the-esp32-floor)). ESP-IDF's eFuse anti-rollback runs on the esp32c3 QEMU machine only (`ESP_ANTI_ROLLBACK_TARGETS`, `boards/esp32-qemu/profile.mk`), where `TFW_L0_FUSE_FLOOR` makes the floor the higher of fuse and record (`mk/arch/esp32-targets.mk`); the flag is off on every other target and both boards |
| Cortex-M33 under TF-M | MCUboot's security counter in TF-M's non-volatile counters |

No new EEPROM byte is needed. Every OTA record (`boot_state` at offset 48, the
swap journal, the confirm request) is already inside `[0x000, 0x140)`
(`TFW_BOOT_EE_LEN`, #125), and `0x135`–`0x13F` is spare.

## Firmware and application together

One image holds both. An application repository links one application into
one image, with no dynamic loading (row `application-sdk`). That gives one
trailer, one measurement, one security version, one floor and one trial. The
version for people is the application descriptor's, which `APP_INFO` reports.
The application's hooks are `tfw_app_before_update` before every installing
reset and `tfw_app_after_update` on the trial boot (`include/tfw/app.h`).
Neither confirms anything.

## Seams

This project keeps no registry, store or update server (CLAUDE.md L1, L2). The
requirements on each repo are in the ADR, "Seams".

| Owner | Seam | Issue |
|---|---|---|
| go-trusted-platform | `device-ota`: the device-facing endpoint delivers the image and sends `OTA_AUTH`, `OTA_ACTIVATE` and `OTA_CONFIRM` through `sdk/go`; control-plane confirm after attestation | to file |
| go-xkms | `firmware-reference-values`: each image's signed CoRIM in the reference-values store, keyed by board id, application and security version; re-exported by go-quicbaas | to file |
| go-quicbaas | each image and its signed SUIT envelope, keyed the same way, served through `sdk/go` | to file |
| go-xkms | the image key and manifest signer, one per board id; signing the authorization; the provisioning row that places the verification key in the element | to file |
| qrdb | `ota-permissions`: `ota.activate` and `ota.confirm`, tenant-scoped | to file |

## Requirements

Items 3, 4, 6, 7, 8 and 11 are met on main, each with where; every other item
is unmet ([engineering.md](engineering.md)).

1. The ATmega328P store row fits its boot section. Decided (option (a)): the 328P's tfw-boot keeps signature verification and
   activation and drops the `PREV` restore and the confirm, so a failed
   activation is recovered by reflash; rollback stays on the 2560 and 32U4
   rows where it fits. The row links `boot_swap_none.c` in place of
   `boot_prev.c` (`BOOT_PREV ?= 0` in the 328P's `profile.mk`). That row overflows its
   4096-byte boot section (the part's largest `BOOTSZ`) while the base row
   fits (`make bootloader-candidate`). It is not in `BOOT_SUPPORTED`; the
   open work is in #618
   ([architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)).
2. The ATmega32U4: the same, with its stager fitting the budget. The
   controller is named in the build (`ETH_CHIP ?= w5100` in
   `boards/atmega32u4/profile.mk`), and `board.c` flags D4, D10, the ICSP
   pins 14 to 16 and D17 `TFW_PIN_ETH`. `ETH` stays 0 by default
   (`mk/firmware.mk`). `make firmware BOARD=atmega32u4 ETH=1` does not fit
   its 14 336-byte budget, with or without the stager (`OTA_STAGE=0`). The
   restore from `PREV` is not on a `BOOT_SUPPORTED` row: its candidate,
   `atmega32u4:atecc608a:atecc608a:atecc608a:0:1`, overflows the 4 096-byte
   section (
   [engineering.md](engineering.md#the-32u4-measured),
   [architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)),
   `BOOTSZ` is at its maximum, and the same decision keeps the 32U4's
   rollback only where it fits. While the row does not fit, the 32U4 boot is
   the `:0:0` row.
3. The ATmega2560 application's size with the manifest check, measured on the
   CI image. Met: "Measurements" below.
4. No manifest check on the 328P and 32U4 (option (a), as requirement 1). Met:
   both applications link `ota_manifest_none.c`, and `make` refuses
   `OTA_MANIFEST=1` on `BOARD=atmega328p` and `BOARD=atmega32u4`
   (`mk/firmware.mk`; `scripts/test_manifest_refused.py`).
5. The manifest check on the soft tier, with a home for its verification key
   (open question 2 below).
6. `OTA_AUTH`, `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP, the authorization
   ending with its connection (ADR open question 8). Met: the three are admitted
   over TCP (`src/proto/link_eth.c`), and the transport
   drops the authorization when a frame comes on another connection
   (`tfw_link_new_conn`; `test/unit/test_ota_hold_link.c`,
   `TestE2EOTAAuthSessionEndsWithItsConnection`,
   `TestE2EOTAControlOverTCPNeedsASessionOfItsOwn`).
7. One update path per image on the ATmega2560. Met:
   `make bootloader` refuses a 2560 build with both `BOOT_OTA=1` and
   `BOOT_STORE=1` (`mk/boot.mk`; [architecture.md](architecture.md), "The
   2560 with OTA and the store").
8. No stale `MARK` after a UART update. Met by one update path
   per image: no row links both a boot session and the store. A future row
   that does takes option 3, the boot taking a staged image only when the
   platform block says the application staged one.
9. Every bench board reflashed with an image whose trailer carries its board id.
10. The provisioning seam: `tfwprov` writes go-xkms's exported key into the
    element's slot, and the SPEC mirrors go-xkms's row.
11. The tfw-boot A/B on the generic Cortex-M port (mps2-an505), its slot
    geometry as boot-HAL data. Met: `boot/boot_swap.c` under QEMU, the
    geometry in `boot/hal/cortex-m/boot_slots.h` ([engineering.md](engineering.md),
    "The row on main").
12. The Cortex-M33 under TF-M: `0x68`–`0x6E` mapped onto PSA Firmware Update
    in the non-secure application (open question 3 below).
13. The i.MX 95 M7 under AHAB (with #15).
14. The ESP32-P4 eFuse anti-rollback on the board (open question 4 below). The software
    floor in `tfw_floor` runs on both ESP32 boards without it ("Where the
    anti-rollback floor lives"); the fuse-backed floor stays behind
    `TFW_L0_FUSE_FLOOR`, off by default, and no fuse is burnt on any board before the first v1
    release candidate.

## Measurements

The ATmega2560 application with and without the manifest check (requirement
3). The build is CI's row, `make firmware BOARD=atmega2560
CRYPTO=atecc608a` (the Ethernet image, W5100, stager on), read by `make
firmware`'s own size check. The toolchain is avr-gcc 14.2.0 (Debian gcc-avr
1:14.2.0-2, binutils-avr 2.43.50.20250108-1, avr-libc 1:2.2.1-1), unpacked as
in [wiznet-probe.md](../development/wiznet-probe.md), "Toolchain".

| Image | Flash | RAM |
|---|---|---|
| With the manifest check (`OTA_MANIFEST := 1`, the profile's: `src/core/ota_manifest.c`, `src/core/suit.c`) | 28 802 / 65 536 | 1 210 / 2 048 |
| Without (`OTA_MANIFEST=0`: `src/core/ota_manifest_none.c`) | 25 030 / 65 536 | 1 192 / 2 048 |
| The check's cost | 3 772 | 18 |

The ADR's estimate is about 3 086 bytes: 2 886 for the reader, linked against
stubs, plus up to 200 for the check.

## Open questions for the owner

Each is open in the docs named. This page only gathers them. The questions
already decided are recorded in the ADR, "Still PROPOSED: open questions".

1. How the 32U4's restore fits a 4 KB boot section (decided
   for the 328P: option (a), no restore; [architecture.md](architecture.md),
   "The store on the 4 KB parts").
2. One key per board id for both the trailer and the manifest, and whether the
   soft tier gets a stored key to check the manifest (ADR open question 4;
   engineering.md).
3. The Cortex-M33 path: the RP2350 under TF-M or its boot ROM's A/B; PSA FWU
   as the device side of `device-ota`; whether `tfw.ParseImage` reads
   MCUboot's header (ADR open question 9).
4. Which releases advance a board's eFuse floor on the ESP32-P4. Decided in
   part: none before the first v1 production release candidate, no fuse burn
   on any board before it, and a fuse simulation tier first. Before it the
   floor is the software record in `tfw_floor` ([api.md](api.md),
   "ESP32").
