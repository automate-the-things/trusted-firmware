# tfw-boot — usage

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

`tfw-boot` is the bootloader that runs before your application on every reset.
This page covers what you do with it as an operator on the AVR boards. For
every flag see [cli.md](cli.md); for the wire protocol see [api.md](api.md).

## Prerequisites

- A board with `BOOTRST` programmed and an ISP programmer — `tfw-boot` cannot
  be installed over a serial bootloader, because the boot section is the one
  region a running bootloader cannot write to itself.
- For secure boot rather than measured-only boot, an ATECC608A on the board
  and a device that has been through provisioning
  (see [../device-provisioning/user.md](../device-provisioning/user.md)).

## Build and flash a bootloader

```sh
make bootloader BOARD=atmega328p BOOT_TIER=atecc608a \
     BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=0
make boot-flash BOARD=atmega328p BOOT_TIER=atecc608a \
     BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=0 ISP_PROG=usbasp ISP_PORT=usb
```

`boot-flash` builds what its own variables name, so it takes the same
`BOOT_*` variables as `bootloader`. A combination that is not a row of
`BOOT_SUPPORTED` (`mk/boot.mk`) is refused, and the refusal names the rows that
fit the board. Pick the row for your board from [cli.md](cli.md)'s table.

- The 328P and the 32U4 have one row each, `BOOT_OTA=0 BOOT_STORE=0`, so
  recovery from a bad image needs a programmer.
- The `atmega2560` has three element rows: the base row, `BOOT_OTA=1`
  (tfw-boot's own serial session, which keeps the device reachable over UART)
  and `BOOT_STORE=1` (an image the application staged in the external store).
  `BOOT_OTA=1 BOOT_STORE=1` is refused: each image takes one update path.
- Every AVR row needs the ATECC608, except the `atmega2560`'s
  development-only soft row
  (`BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0`).
- The ATtiny85 has no boot section and no `tfw-boot`.

`BOOT_FIRST_FLASH=1` acts only on a part whose `EESAVE` is not programmed:
`boot-flash` first reads the fuse and lock bytes, the EEPROM and the flash into
`build/records/factory-<board>-<UTC>.mk` and its two `.bin` files, then programs
`EESAVE` alone, reads the fuse back, and only then erases and flashes
(`mk/arch/avr.mk`). With `EESAVE` already programmed it takes no record. The
provisioning procedure programs `EESAVE` in its step 2, so it records the part
by hand before its first write
([../device-provisioning/user.md](../device-provisioning/user.md)).

Order matters, because `boot-flash` chip-erases the part (see [cli.md](cli.md)):

1. Provision first, through the board's stock bootloader, steps 1 to 7 of
   [../device-provisioning/user.md](../device-provisioning/user.md). Step 7
   writes the image key into element slot 2
   (`tfwprov --write-pubkey <file> --slot 2 <port>`); `tfwprov --commit` does
   not. Until the element holds the image key, `tfw-boot` has nothing to verify
   an image against, the provisioning image included, and stays in recovery.
2. `make boot-flash`. The element keeps its keys, and the application is
   erased. The EEPROM, which holds the platform block, survives the erase only
   with `EESAVE` programmed, so `boot-flash` reads the fuse first and refuses if
   it is not. It prints the `avrdude -U hfuse:w:…:m` that programs `EESAVE` for
   this board; run it and `boot-flash` again. Or pass `BOOT_EEPROM_RESTORE=1`,
   and `boot-flash` saves the EEPROM under `build/records/`, flashes, writes
   it back and checks it (see [cli.md](cli.md)). Never erase the part another way.
3. Install the signed production image, below.
4. The lock bits, last: they stop ISP writes, and a chip erase clears them.

## Install the application under tfw-boot

The board's stock bootloader is gone once `boot-flash` has run, so `make flash`
with the board's default programmer (`arduino`, `wiring`) has nothing to talk
to. `tfw-boot` speaks no programmer protocol: in recovery a `BOOT_OTA=1` build
answers only `PING`, `RESET`, `OTA_BEGIN`, `OTA_DATA`, `OTA_END` and
`OTA_STATUS` (`tfw_boot_session_handle`, `boot/boot_session.c`), and a
`BOOT_OTA=0` AVR build answers nothing.

`tfw-boot` boots only an image that carries trailer v1 in the last 128 bytes of
the application region (`TFW_BOOT_TRAILER_ADDR`, `include/tfw/boot.h`), for this
board's id, at or above the floor, whose measurement matches and whose
signature verifies against the image key in the element
(`tfw_boot_evaluate`, `boot/boot_policy.c`). Anything else stays in recovery:
no trailer is `TFW_ERR_UNSUPPORTED`, a wrong measurement or signature
`TFW_ERR_CRYPTO`. `make firmware` writes no trailer, and this tree holds no
signing key: the image key is go-xkms's
([../ota/architecture.md](../ota/architecture.md)). Name the board and tier:
with no `BOARD` both targets act on `atmega328p` (`mk/firmware.mk`).

```sh
make image-tbs BOARD=<board> CRYPTO=<tier> IMAGE_VERSION=<n>
make image-seal BOARD=<board> CRYPTO=<tier> IMAGE_SIG=<file>
```

`image-tbs` writes the trailer's to-be-signed bytes; go-xkms signs them;
`image-seal` writes the signed image twice, as the OTA stream (`.stream`) and
as the application region (`.region`) (`mk/suit.mk`). On the `atmega2560`'s
`atecc608a` and `auto` tiers the image also carries a SUIT manifest, and
`image-seal` refuses until it exists: run `make suit-tbs` and `make
suit-envelope` first, as in [../ota/user.md](../ota/user.md).
The one exception is the bench Mega's soft tier, which is development only:
there `make bench-sign` signs with a bench key kept outside the tree
([its bench page](../development/bench/mega2560.md#the-soft-roots-key-and-uds-development-only)).

There are two routes for a signed image:

- **ISP, after `boot-flash`.** Write the `.region` file `image-seal` printed
  with avrdude and `-D`, so the boot section is not erased:

  ```sh
  avrdude -c <isp-prog> -P <isp-port> -p <part> -D -U flash:w:<image>.region:r
  ```

  No make target writes it. `make flash` is not this route: it always writes
  the build's unsigned `trusted-firmware.hex` (`flash` in `mk/firmware.mk`),
  which `tfw-boot` refuses, whatever programmer it is given. ISP
  cannot program a page that is not erased, so this works only into the blank
  region `boot-flash` leaves. To replace an application over ISP, run
  `boot-flash` again with the same variables and then write the application.
  Do it before the lock bits are set.
- **Over the wire**, on the `atmega2560`: tfw-boot's serial session on the
  `BOOT_OTA=1` row, as in "Update the application" below, or, on the
  `BOOT_STORE=1` row, the application's stager, in one connection:
  `tfwctl <port> ota-stage --activate=now --sig-file=<sig> <image>`. Each
  new connection resets a Mega on USB serial, which loses the staged state,
  and activation needs the signature ([../host-sdk/cli.md](../host-sdk/cli.md),
  [Activate the image](../ota/user.md#activate-the-image)).

On the element tier `tfw-boot` verifies against the image key in element
slot 2, which provisioning step 7 writes. On the soft tier the key is compiled
into the bootloader (`boot/verify/verify_p256_soft.c`). Neither backend can
read its key back, so on every `BOOT_SUPPORTED` row `tfw-boot` does not check
the pinned public-key hash in reserved EEPROM (`tfw_boot_pubkey`,
`boot/boot_policy.h`). A bootloader on an element that holds no image key has
nothing to verify against and stays in recovery.

## Tell whether a device is running your application or the bootloader

```sh
tfwctl <port> caps
```

A bootloader with a session (`BOOT_OTA=1`) answers `TFW_ERR_UNKNOWN_CMD` to
every application command, `caps` included. `ping` is answered identically by
both images, so it distinguishes "no device" from "device present, in the
bootloader."

## Send a device to the bootloader deliberately

```sh
tfwctl <port> reset boot
```

The application resets; with `BOOTRST` programmed, `tfw-boot` always runs
first afterward and decides whether to jump back into the application.

## Update the application (BOOT_OTA=1 only)

On the `atmega2560`'s `BOOT_OTA=1` row, tfw-boot itself takes the image over
UART. The application is built `OTA_STAGE=0`. `sdk/go`'s `StageImage` and
`Upload` send `OTA_BEGIN`, `OTA_DATA` and `OTA_END`, the same calls that drive
the application's stager ([../ota/api.md](../ota/api.md)); [api.md](api.md) has
the payloads.

To reach the session on a device that is working, send `RESET` with mode 1
(`tfwctl <port> reset boot`, or `Device.Reset(ctx, ResetBootloader)`; on the
element tier authenticate first, else `TFW_ERR_AUTH_REQUIRED`). The device
restarts into `tfw-boot`, which sends an `EVENT` with status `TFW_OK` and no
payload and answers `PING`. Begin within 10 seconds: each accepted
`OTA_BEGIN`/`OTA_DATA`/`OTA_END` restarts that wait, but the whole session is
capped at 60 seconds and gets one attempt -- the first `OTA_END` that fails or
does not verify ends it, and the device boots the image it had. Send full
60-byte chunks (`TFW_MAX_PAYLOAD` less the 4-byte offset) and answer promptly.
A board with no tfw-boot session (the ATtiny85, the ESP32 boards), and a
two-slot image built for the store (`OTA_STAGE=1` with `BOOT_AB=1`, as on the
2560), refuse mode 1 with `TFW_ERR_UNSUPPORTED`; a `BOOT_OTA=0` tfw-boot opens
no session and boots the application again.

1. `OTA_BEGIN` declares the whole image length, trailer included.
2. `OTA_DATA` chunks are written to the secondary slot as they arrive; the
   primary slot keeps the running image whole until the swap.
3. `OTA_END` succeeding means every byte arrived — **not** that the image
   verified. The device then checks the image in the secondary, swaps it into
   the primary, checks it again, and reports the result as an unsolicited
   `EVENT`.
4. Only a verified image runs, and it runs once on trial
   ([../ota/user.md](../ota/user.md)). An image refused in the secondary is
   never swapped in, one refused in the primary swaps back, and either way the
   previous image is as it was. A trial that ends without a confirm rolls
   back to the previous image.

On a single-slot session row (`mps2-an505`'s `BOOT_OTA=1`), tfw-boot writes
the image in place: the device has no bootable application between the
first page written and a verified `OTA_END`, and a reset in that window
leaves the bootloader in charge, not a crash (`boot/boot_ota.h`).

## Recover a device that won't leave the bootloader

- **`BOOT_OTA=1` boards** report why over the wire: connect at the board's
  configured baud and read the `EVENT` frame `tfw-boot` sends on entry. The
  status matches [engineering.md](engineering.md)'s error table — most often
  a downgrade (`TFW_ERR_PROTECTED_REGION`), a tampered or unsigned image
  (`TFW_ERR_CRYPTO`), or a device that was never provisioned
  (`TFW_ERR_NOT_PROVISIONED`). Send a new, correctly signed image at or above
  the device's floor; the `EVENT` carries a status and no payload, so it does
  not report the floor (`boot/recovery/recovery_ota.c`).
- **`BOOT_OTA=0` AVR boards** give no signal at all — the device sleeps with
  interrupts off (`boot/hal/avr/recovery_halt.c`). The 328P's 4 KB boot section
  has no room for the framer. Recovery requires an ISP programmer and a
  known-good application image.
- **A device stuck in the bootloader immediately after a fresh flash** almost
  always means provisioning didn't run, or the image was signed with a different key
  than the one `tfw-boot` verifies against: re-check the image key in element
  slot 2 (element tier) or the key the bootloader was built with (soft tier).

## What this cannot do

- It cannot downgrade a device below its recorded security version — that is
  the anti-rollback floor working as intended, not a bug to work around.
- It cannot recover a `BOOT_OTA=0` board without physical ISP access.
- It cannot skip more than 16 security versions in one update
  (`TFW_BOOT_FLOOR_MAX_STEP`); an image stamped further ahead must be applied
  through intermediate versions first.
