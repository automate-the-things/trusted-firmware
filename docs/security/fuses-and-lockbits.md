# Fuses and lock bits

> **Status: NORMATIVE** · Scope: provisioning, `docs/device-provisioning/user.md` · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.
>
> Several settings on this page are **irreversible**. Read the whole page before
> running anything on a part you care about.

Lock bits are what makes the software tier's UDS worth anything, and what makes
the immutability claim in `docs/dice-attestation/architecture.md`
*partial* rather than absent. They are also the easiest thing in this project to
get permanently wrong.

## What lock bits do and do not do

They stop **external** access: ISP, high-voltage programming, JTAG, debugWIRE.
They do not constrain application code at all. A firmware that exposes a generic
"read any flash address" command has given away everything the lock bits were
protecting, and no fuse setting prevents that.

That is why the protected-resource set exists in the firmware itself, and why
**no boot-loader-section callable is exposed**: one trampoline into the BLS
voids the BLB read barrier from the inside.

## The settings

| Setting | Value | Why |
|---|---|---|
| `BOOTRST` | programmed | the part enters the bootloader on reset, which is what lets `tfw-boot` measure before the application runs |
| `BOOTSZ` | the part's largest: 2048 words (4 KB) on the 328P and 32U4, 4096 words (8 KB) on the 2560 | room for `tfw-boot`: its signature verify and the anti-rollback check |
| `BLB1` mode | **3** | guards the boot section: SPM may not write it, and (E)LPM executing from the application may not read it. This is the barrier the software-tier UDS sits behind |
| `BLB0` mode | **1** (unprogrammed) | guards the application section. Any other mode breaks the update path; see below |
| `LB` mode | 3 | no external read or write of flash or EEPROM; the boot lock bits and fuses are locked too |
| `BODLEVEL` | enabled, 2.7 V (or the part's nearest) | **not optional** — see below |
| `DWEN` | unprogrammed | debugWIRE reads SRAM and defeats everything above |
| `OCDEN` | unprogrammed | same, for parts with on-chip debug |
| `EESAVE` | programmed: the fuse and bit each board's profile names in `BOOT_EESAVE_FUSE` and `BOOT_EESAVE_BIT` (`hfuse` bit 3 on the 328P, the 2560 and the 32U4) | a chip erase then preserves the EEPROM, including the device serial; `make boot-flash` refuses without it (see "Order matters" and [`../development/isp-route.md`](../development/isp-route.md)) |

## The lock byte, per board

The three AVR parts with a boot section share one lock byte layout and one meaning for each boot lock
mode. Each data sheet is listed in
[`../reference/README.md`](../reference/README.md), "Board sources"; the
section numbers are theirs.

| Bits | Name | Guards |
|---|---|---|
| 7:6 | unused | read 1 |
| 5:4 | `BLB12` `BLB11` (`BLB1`) | the **boot loader** section |
| 3:2 | `BLB02` `BLB01` (`BLB0`) | the **application** section |
| 1:0 | `LB2` `LB1` (`LB`) | external programming and verification |

| Mode | `BLB0` (application section) | `BLB1` (boot loader section) |
|---|---|---|
| 1 (11) | no restriction | no restriction |
| 2 (10) | SPM may not write it | SPM may not write it |
| 3 (00) | SPM may not write it, and (E)LPM from the boot section may not read it | SPM may not write it, and (E)LPM from the application may not read it |
| 4 (01) | (E)LPM from the boot section may not read it | (E)LPM from the application may not read it |

| Board | Data sheet | Lock byte table | Boot lock modes | Profile asks (`BOOT_LOCK_PROGRAMMED`) | Operator writes |
|---|---|---|---|---|---|
| `atmega2560` | Atmel-2549Q | §30.1, Table 30-1 | §29.4, Tables 29-2, 29-3 | `LB1 LB2 BLB11 BLB12` (mask `0x33`) | `0x0C` |
| `atmega328p` | DS40002061B | §28.1, Table 28-1 | §27.5, Tables 27-2, 27-3 | `LB1 LB2 BLB11 BLB12` (mask `0x33`) | `0x0C` |
| `atmega32u4` | Atmel-7766J | §28.1, Table 28-1 | §27.4, Tables 27-2, 27-3 | `LB1 LB2 BLB11 BLB12` (mask `0x33`) | `0x0C` |

`make lock-check BOARD=<board>` reads the byte back and refuses the part unless
every bit the profile names reads programmed (`docs/device-provisioning/user.md`).
On the 328P and the 32U4 no soft-root `tfw-boot` fits the 4 KB boot section
(`mk/boot.mk` `BOOT_SUPPORTED` has the element row only), so no UDS sits behind
`BLB1` there; the expected value follows the data sheet all the same.
The fourth AVR board, `attiny85`, has no boot section and its profile names no
`BOOT_LOCK_PROGRAMMED`, so `make lock-check BOARD=attiny85` is refused before
anything is read (the `lock-check` guard in `mk/boot.mk`).

### Why `BLB0` stays unprogrammed

`BLB0` is the application section's lock, not the boot section's. `tfw-boot`
runs from the boot section and needs both things `BLB0` can take away:

- **Verify.** It reads the application image with (E)LPM to hash it before it
  runs it. Mode 3 or 4 forbids (E)LPM from the boot section reading the
  application section, so the verify could not read the image.
- **OTA.** Installing an update writes the application section with SPM, which
  only executes from the boot section. Mode 2 or 3 forbids SPM writing the
  application section, so no update could be installed.

So `0x0C`: `BLB1` and `LB` mode 3, `BLB0` mode 1. The boot section is protected
by `BLB1`; nothing is lost by leaving `BLB0` open, because the application
section holds nothing the application itself may not read.

## The protection, per Cortex-M board

`make lock-check` reads the protection of the `stm32h573i-dk` back ("The
STM32H573's lock check" below). It refuses each other Cortex-M board with that
board's own reason, before a probe is asked anything, and
`make boot-provision-uds` refuses every one. The reason is `CM_LOCK_NONE_WHY`:
the board's `profile.mk` sets it, or `mk/arch/cortex-m.mk` gives the default,
and nothing a caller gives replaces it.

| Board | Where the UDS sits, or will | What is checked, or why it is refused |
|---|---|---|
| `stm32h573i-dk` | flash, in `tfw-boot`'s region | `make lock-check` asks for a closed debug port, `WRP1R_CUR` and `HDP1R_CUR` (RM0481 Rev 6). **No part has been read with it yet.** `make boot-provision-uds` is refused: no lock check can run ahead of the draw of a UDS yet |
| `nrf54l15-dk` | not decided ([its page](../boards/nrf54l15-dk.md), R3) | no lock check yet. The candidate is `UICR` `BOOTCONF`; it is **not confirmed**, because the Nordic data sheet is not in [`docs/reference/`](../reference/README.md) |
| `rp2350-pico2w` | the OTP (#1893) | the soft row is a development row, with its UDS in flash |
| `frdm-mcxn947` | the EdgeLock secure subsystem (#426) | the soft row is a development row. The `enclave` row holds no UDS in flash |
| `mps2-an505`, `mps2-an500` | nowhere: emulated | nothing to lock |

`nucleo-h563zi` and `frdm-imx95-m7` have no soft-root `tfw-boot`, so
`make boot-provision-uds` refuses them for that, and `make lock-check` because
they have no lock check yet. The ESP32 boards are refused in the same two ways:
nothing here reads back the protection of their eFuses.

Each architecture file, `mk/arch/<arch>.mk`, says why a target may not run, in
`ARCH_LOCK_CHECK_REFUSED` and `ARCH_LOCK_OPEN_REFUSED`; an empty value lets it
run. A file that defines neither is refused, and so is a value from the command
line or the environment.

**Never set an option byte, a protection or an OTP bit to get past a refusal.**
Several cannot be undone, and none makes these targets run.

### The STM32H573's lock check

```sh
make lock-check BOARD=stm32h573i-dk CM_FLASH_TOOL=pyocd CM_PROBE_SERIAL=<serial> \
    LOCK_RECORD_KEY=<pem>       # while the debug port is open
make lock-check BOARD=stm32h573i-dk CM_FLASH_TOOL=pyocd CM_PROBE_SERIAL=<serial> \
    LOCK_RECORD_PUBKEY=<pem>    # once it is closed
```

Three things have to hold, and the values are in the board's `profile.mk`:

| Protection | Read from | Locked | Source (RM0481 Rev 6) |
|---|---|---|---|
| the debug port is closed | `DBGMCU_SR` bit 17, through access port 0 | 0 | 66.4, 66.12.4 |
| `tfw-boot`'s four sectors are write protected | `WRP1R_CUR` bit 0 | 0 | 7.11.35 |
| the hide area covers the same four sectors | `HDP1R_CUR` bits 6:0 and 22:16 | first sector 0, last sector 3 | 7.6.2, 7.11.39 |

The product state closes the debug port, and a closed port hides the two
registers. So the two registers are read while the port is open, and the signed
record of that run is what a closed part is judged by:

1. **The port's state is read first.** A run that gets no value stops with
   "debug port state not verifiable".
2. **Port open: the run never passes.** It removes the lock record this probe
   already has, reads the unique id and the two registers, and names each part
   that is open with its register, its value and the value asked for. With
   `LOCK_RECORD_KEY` it writes and signs a new record,
   `build/records/<board>-<serial>-lock.txt` and `.sig`; without the key it
   keeps none. When only the debug port is left, it says that the product state
   is the last step.
3. **Copy the record and its signature to another machine before that step.** A
   closed part cannot give them again.
4. **Port closed: the run verifies the record** with `LOCK_RECORD_PUBKEY`,
   checks that it is of this board and probe, and compares each register in it
   again. Anything short of that is "port closed, protections not verified".

What the check does not show:

- **Which part is on the probe.** A closed part does not give its unique id to
  this check. A pass prints the id in the record. Compare it with the id noted
  for the part, above all when one probe serves several boards.
- **The hide level.** The part denies reads of the hide area only while the hide
  level is 2 or more (7.6.2), and no option byte shows the level. `tfw-boot`
  raises it from 1 to 2 before the application starts, and starts no application
  when it does not rise. The level alone hides nothing: with the factory's
  option bytes the hide area has no size, and the application can read all of
  `tfw-boot`'s region. Only with the area set over the four sectors, as in the
  table above, is the application denied them. The check cannot see which
  `tfw-boot` the part runs, and one that does not raise the level leaves the area
  open. No part has run this step yet (#1902).
- **A part with TrustZone on.** Its registers may give no answer, or zero, to a
  Non-secure read. The run calls the state unreadable, judges nothing and keeps
  no record. TrustZone has to be off before the check, and nothing here turns
  it off.

The kit's own ST-LINK is a debug probe too, so a board with nothing plugged
into it but USB can be read this way. The target asks for its serial in
`CM_PROBE_SERIAL` and never picks a probe.

No command of the target writes to the part. `writeap` puts an address in
access port 0's address register, which is in the debug port. `CM_PROBE_ARGS`
takes only `-f <rate>` here, because pyOCD takes further commands and scripts
from its options. The board's page says what is
[still to confirm on a part](../boards/stm32h573i-dk.md#the-lock-check).

## Brown-out detection is a security setting here, not a reliability one

`BODLEVEL` must be enabled and verified at provisioning.

An EEPROM write on a sagging supply does not fail cleanly — it corrupts. This
EEPROM holds platform-reserved material in `0x000`–`0x13F` (the bound is
`TFW_BOOT_EE_LEN`, 320 bytes): the state of an update trial, the device serial,
the operator public key and, on a soft root, the anti-rollback floor. An element
root keeps its floor in the element's counter. The block ends in a CRC
(`include/tfw/boot.h`). When the CRC does not match, `tfw-boot` starts no
application and does not write the block again: the device stays in recovery
until the block is repaired with a programmer (`boot/boot_main.c`,
`boot/boot_store.c`).

With BOD enabled the part halts below the threshold instead of writing.

## Order matters, and one of these is a trap

The order is the one in
[`../device-provisioning/user.md`](../device-provisioning/user.md#task-provision-a-new-part),
and each step needs the state the one before leaves:

- **Before step 1.** Record the part as it arrived, over ISP, before any write: every fuse byte,
   the lock byte, the EEPROM and the flash (the `avrdude` read in the
   provisioning guide). A record taken after a fuse write holds the changed
   value, not the factory one.
- **Step 1.** Write the platform-reserved EEPROM region (`tfwprov --bake-eeprom`, then
   `avrdude -D`), before anything is flashed.
- **Step 2.** Fuses: `EESAVE` programmed, then `BOOTRST`, `BOOTSZ`, `BODLEVEL` enabled,
   `DWEN` off, with an `hfuse` value that keeps `EESAVE` programmed. The stock
   bootloader stays in place: steps 3 to 7 run through it.
- **Step 3.** Flash the provisioning application (`make PROVISION=1 flash`).
- **Steps 4 to 6.** Provision the element (`tfwprov --dry-run`, `--commit`) and
   **verify by reading back** (`tfwprov --verify`).
- **Step 7.** Write the image public key into element slot 2
   (`tfwprov --write-pubkey`). The element tier of `tfw-boot` verifies every
   image against it; without it `tfw-boot` starts no application.
- **Step 8.** Flash the bootloader (`make boot-flash`), then the signed production
   application over ISP. `boot-flash` reads the fuse byte and bit the board's
   profile names (`BOOT_EESAVE_FUSE`, `BOOT_EESAVE_BIT`) before its chip
   erase and refuses unless that bit reads 0 (`EESAVE` programmed); the erase
   keeps the EEPROM and removes the stock bootloader and the provisioning
   image (`ARCH_BOOT_FLASH` in `mk/arch/avr.mk`). Two switches replace that
   refusal, and only one may be given: `BOOT_FIRST_FLASH=1` (below), and
   `BOOT_EEPROM_RESTORE=1`, which saves the EEPROM, flashes, writes it back and
   compares.
   A soft root has no element, so steps 3 to 7 do not apply, and
   `make boot-provision-uds` takes the place of `make boot-flash`: it writes
   the release `tfw-boot` with the image public key and a fresh UDS in it,
   through `boot-flash` and its checks. It writes no lock bit. It reads the
   lock byte first and writes nothing when `LB1` or `LB2` is programmed or the
   byte cannot be read (`ARCH_LOCK_OPEN` in `mk/arch/avr.mk`), because its chip
   erase would clear the lock and take the UDS of a provisioned part. The
   ATmega2560's factory byte, `0xCF`, has only `BLB1` programmed and is let
   through.
- **Step 9.** Lock bits last, then `make lock-check`. On a soft root the UDS is
   readable over ISP until this step, so the part is not provisioned until
   `make lock-check` passes.

`make boot-flash BOOT_FIRST_FLASH=1` is not part of this order. On a part
whose `EESAVE` is not programmed it reads `lfuse hfuse efuse lock`, the EEPROM
and the flash into a factory record under `build/records/`, programs `EESAVE` alone,
reads it back, and flashes `tfw-boot` only if it held
(`ARCH_BOOT_FIRST_FLASH` in `mk/arch/avr.mk`). Its chip erase removes the
stock bootloader, so it suits only a part that needs nothing from that
bootloader, such as a bench board with no element to provision. When `EESAVE`
already reads programmed, `BOOT_FIRST_FLASH=1` flashes at once and writes no
record (`ARCH_BOOT_FLASH`, pinned by
`test_first_flash_on_a_programmed_part_writes_no_fuse_and_no_record` in
`scripts/test_boot_flash_eesave.py`).

**The trap:** lock bits can only be cleared by a chip erase, and a chip erase
also erases the flash. So setting them before the image is final costs a full
re-flash, and setting `LB` mode 3 before you have verified the EEPROM contents
costs you the ability to verify them at all.

**The second trap:** `DWEN` is a fuse, not a lock bit, and once programmed it
cannot be cleared over ISP — only over debugWIRE or with high-voltage
programming. A part shipped with `DWEN` programmed and lock bits set is a part
with an open debug channel you can no longer close over ISP.

## An ATECC608A cannot be unlocked

Locking the element's config zone and data zone is **permanent**. There is no
erase, no reset, no factory command. A wrong configuration template bricks the
part.

This is the entire reason `tfwprov` has three separate modes rather than one:

```sh
tfwprov --dry-run --config <your-template>.conf <port>
tfwprov --verify --config <your-template>.conf <port>
tfwprov --commit --yes-i-mean-it --config <your-template>.conf <port>   # IRREVERSIBLE
```

Every flag goes before the port. A flag after it is not read: `tfwprov`
prints its usage, exits 2 and writes nothing. Commit only your own reviewed
template, never `sdk/go/templates/atecc608a-dice.conf`: its blocks and lock CRCs are placeholders
([provisioning, step 5](../device-provisioning/user.md#task-provision-a-new-part)).

`--dry-run` reads the part, prints the plan and changes nothing. `--verify` reads the part back:
both zone locks and the DeviceID key. It reports the template's config blocks as
unchecked, because a locked config zone is not read back. `--commit` is the only one of
the three that writes, and it requires the flag that cannot be typed by accident.

**Do the first commit on a spare part.** Not as a precaution — as the
procedure.

The same three modes provision an ESP32 part of the `hmac-p256` tier, which has
no element and takes no `--config`. There `--commit` burns the UDS into an eFuse
key block. That is permanent too: `tfwprov` refuses a part that already holds a
UDS
([provision an eFuse-UDS
part](../device-provisioning/user.md#task-provision-an-efuse-uds-part)).

## Decommissioning

A locked element is retired with the board. There is no path back.

The decommission procedure is therefore: revoke the DeviceID certificate, delete
the registry record, and — where the MCU allows it — chip-erase the part. The
element stays locked and stays with the board. This is written down so nobody
plans around an unlock that does not exist.

A bench AVR board is put back as it left the factory by `make board-restore`,
from the factory record: the `ARCH_FACTORY_BYTES` (`lfuse hfuse efuse lock`)
read before the project's first write to the board (the read before step 1
above, or the record `BOOT_FIRST_FLASH=1` writes under `build/records/`), carried as `FACTORY_LFUSE`, `FACTORY_HFUSE`,
`FACTORY_EFUSE`, `FACTORY_LOCK` and `FACTORY_BOOT_HEX_SHA256` in the board's
profile (only `boards/atmega2560/profile.mk` carries them); it flashes the
stock bootloader behind the same `EESAVE` guard, then writes the fuses and the
factory lock byte last, and reads each back (`mk/board-restore.mk`,
`ARCH_BOARD_RESTORE` in `mk/arch/avr.mk`). The record exists only if someone took it
before the first write; a board with no record has no `FACTORY_*` lines, and
`make board-restore` cannot put it back.

## Verification

A provisioned device meets every item below. The second column says what in
this repository checks it.

| What must be true | What checks it |
|---|---|
| Every fuse byte matches the template | No command here compares them. `make boot-flash` reads the `EESAVE` fuse and refuses without it, and with `BOOT_FIRST_FLASH=1` reads every fuse byte into the factory record |
| The lock byte is set | `make lock-check` reads it over ISP and refuses unless every bit the board's `BOOT_LOCK_PROGRAMMED` names is programmed. No command compares the whole byte with the template |
| On the `stm32h573i-dk`, the debug port is closed and `tfw-boot`'s region is write protected and in the hide area | `make lock-check` over a debug probe, with the signed record of the part ("The STM32H573's lock check") |
| The element's config zone is locked | `tfwprov --verify` |
| The element's data zone is locked | `tfwprov --verify` |
| The element's config zone holds what the template wrote | No command here checks this. `tfwprov --verify` says that it does not read config blocks 2 and 3 back |
| The element's serial number is the one recorded | No command here compares it. `tfwprov --dry-run`, `--verify` and `--commit` each read and print it |
| The device serial in EEPROM is the one recorded | No command here compares it. `tfwctl eeprom-read` reads it, 16 bytes at `TFW_BOOT_EE_O_SERIAL` (`0x034`) in two reads of 8. An image with the operator session answers only inside one (`tfwctl auth`) |
| Slot 0 holds a DeviceID key | `tfwprov --verify` |
| Slot 1 is not readable | No command here checks this |

A device that fails any of these is not provisioned, whatever earlier steps
appeared to succeed. A pass of `tfwprov --verify` covers only its three rows.

## What this deliberately does not do

- **No fuse writing from the firmware.** Fuses are set by the programmer over
  ISP, at provisioning, by a person or a jig. A command that could change them
  would be a command that could unlock the part.
- **No lock-bit reporting as a security claim.** `CAPS` reports the crypto tier,
  not the fuse state. The firmware cannot read the lock bits in a way an
  attacker could not also forge, so the authority on whether a device was
  provisioned correctly is the provisioning record, not the device.
