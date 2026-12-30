# Flashing

> **Status: NORMATIVE** · Scope: `mk/arch/avr.mk`, `mk/arch/cortex-m-targets.mk` (`bench-flash`), `boards/*/profile.mk` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Nothing here runs in CI. CI touches no hardware and no USB device at all.

We write no flasher. `avrdude` is the AVR boards' tool; the Makefile calls it
with the board's own settings from `boards/<board>/profile.mk`. A Cortex-M
board names its tool there too (`CM_FLASH_TOOL`):
[its signed set](#writing-a-cortex-m-boards-signed-set) is written below.

```sh
make BOARD=atmega328p firmware
make BOARD=atmega328p flash AVRDUDE_PORT=<port>
```

`AVRDUDE_PORT` defaults per board, in the board's `profile.mk`; the
Makefile sets no default of its own. The ATtiny85 default is `usb`. It is the
one setting you will usually override.

`AVRDUDE_PART`, `AVRDUDE_PROG` and `AVRDUDE_BAUD` come from
the profile. The `atmega328p` profile is `arduino` at 115200, for the Optiboot
of an Uno or a new Nano. A Nano with the old bootloader needs
`AVRDUDE_BAUD=57600` on the command line. A wrong baud rate looks like a dead
board.

## Which image

The crypto tier is part of the build path, so the two tiers are separate
artifacts:

```
build/<board>/soft/trusted-firmware.hex        no element; software tier
build/<board>/atecc608a/trusted-firmware.hex   DICE-HW
```

A board builds the tiers in `BOARD_TIERS` in its `profile.mk`. The
`atmega328p` builds only `atecc608a`, its default, and refuses `CRYPTO=soft`
and `CRYPTO=auto` (`BOARD_REFUSED_TIERS`).

`make BOARD=<board> CRYPTO=atecc608a firmware` builds the element image. It
drives the ATECC608C (MIKROE-6774 Click board). It talks to the TFLXTLS part at
the address and bus speed in `boards/<board>/board_profile.h`
(`TFW_ELEMENT_I2C_ADDR`, `TFW_ELEMENT_I2C_HZ`): `0x36` at 100 kHz, on the TWI
pins, Nano A4/A5 and Mega D20/D21. Set the Click's JP1 to 5V
before powering it. The wiring and sources are in
[device provisioning](../device-provisioning/engineering.md#the-atecc608c-mikroe-6774-click-board).

Flashing the element image onto a board with no element is not an error: the
provider probes for the part, does not find it, reports `TFW_CRYPTO_NONE` in
`CAPS` and refuses every crypto operation. That is the correct behaviour — but
it is not the same as the software tier, which has a UDS in flash and will sign
once provisioned.

## Bring-up

```sh
tfwctl <port> ping
tfwctl <port> caps      # board id, pin count, crypto tier, algorithms
tfwctl <port> pin 13    # one pin's descriptor
```

Flashing itself, and the `avrdude` invocation right before it, both open the
port and both reset the board via DTR the same way `tfwctl` opening it does.
That reset costs about a second before the just-flashed application starts
answering: the SDK's connect step waits for the firmware's own BOOT event
(bounded, ~2 s) before sending `PING`, so the first `tfwctl` invocation right
after a flash succeeds without a manual pause. This is a property of the SDK's
`Device`, not of `avrdude` or the bootloader — a raw terminal program (e.g.
`screen`, `minicom`) opened on the port still needs to wait out the reset
itself.

The ~2 s default assumes a bootloader that runs briefly and jumps, which the
stock Arduino bootloader does. **A `tfw-boot` image built with
`BOOT_MEASURE=atecc608a` does not**: it measures the application through the
element, one SHA command per 64-byte block. Each costs about 7 ms on the
100 kHz bus, plus the element's execution time, for which the driver allows
36 ms (`TFW_ATECC_T_SHA`). So bringing up anything but a small
image on that configuration needs `tfwctl -boot-wait <longer>`, sized to the
image just flashed, or the first `PING` will still be sent before the
application has started.

Then the one check that proves the scheduler is real:

```sh
tfwctl <port> timer 13 1 5s
# now unplug the host. The LED must still go out at 5 s.
```

If it does not, the timer is being driven from the host somewhere and the safety
property this firmware exists to provide is not there.

## Conformance on the board

Once the image is flashed, run the SDK's cross-implementation suite against it:

```sh
make hw-test BOARD=atmega2560 PORT=<port>
```

This is the suite `make sdk-test` runs against `tfwsim`. Each test resets the
board by pulsing DTR and waits for its BOOT event, so the run needs no manual
reset and works even on a port left with `-hupcl`. `BOARD` must be the board
on the port, because `CAPS` is checked against it. The target flashes nothing
and fails when the port is missing or the board is silent. See
[testing](testing.md#the-suite-on-a-real-board--make-hw-test-not-a-gate).

## Baking the platform block on a bench board

A board that still runs its stock serial bootloader and has no ISP programmer
on it gets its platform identity block from the bench bake image: a separate
image that carries the block `tfwprov --bake-eeprom` produces, writes it into
`[0x000, 0x0C0)`, prints one line and halts. On the Mega:

```sh
make platform-bake       BOARD=atmega2560 SERIAL=<16-byte hex>
make platform-bake-flash BOARD=atmega2560 SERIAL=<16-byte hex> AVRDUDE_PORT=<dev>
# then read the one line at 115200:
#   platform-bake board=atmega2560 serial=<hex> result=baked
make BOARD=atmega2560 firmware
make BOARD=atmega2560 flash AVRDUDE_PORT=<dev>
```

`result=` is `baked`, `already` (the block was there — what a second, DTR-reset
run prints), `refused` (a different valid block was there and is left alone) or
`readback-failed`. `make flash` passes `-D`, so flashing the application
afterwards keeps the block. This is a bench path only: it needs the ability to
flash arbitrary code, which already owns the part; a production part runs
`tfw-boot`, which takes signed images only, and the bake image is never
vendor-signed. See [device provisioning](../device-provisioning/user.md#task-bake-the-block-on-a-bench-board-through-its-stock-bootloader).

## Re-provisioning a board over ISP

The bench commands for re-provisioning the Mega are in [the
ISP route record](isp-route.md#the-stock-mega-re-provisioned-over-isp):
the EEPROM read before anything writes, and the image written with `-D`. What
this project's tools add to that route is below. `ISP_PROG`/`ISP_PORT`
default to `usbasp`/`usb`. The Mega with the element and the Ethernet shield:

```sh
ROW="BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=1"

# The EEPROM image: platform block and network block, one file: the 192-byte
# platform block at 0x000 and the 32-byte network block at 0x140.
make build/tools/tfwprov
build/tools/tfwprov --bake-eeprom --serial <16-byte hex> \
        --operator-pubkey <64-byte hex> \
        --bake-netblock --mac <mac> --ip 198.51.100.22/24 \
        --gateway 0.0.0.0 --endpoint 198.51.100.1:7020 \
        --out build/eeprom.eep

# tfw-boot. boot-flash reads EESAVE first and will not erase the EEPROM.
# With EESAVE unprogrammed it refuses and prints the hfuse write that
# programs it. BOOT_FIRST_FLASH=1 writes the board's factory record first
# and then programs EESAVE. BOOT_EEPROM_RESTORE=1 saves, flashes, restores
# and compares the EEPROM.
make boot-flash BOARD=atmega2560 $ROW

# The signed application: see ../secure-boot/user.md.
```

No step here chip-erases except `boot-flash`, and that one only behind its
`EESAVE` check ([../secure-boot/cli.md](../secure-boot/cli.md)). Never run a
bare `avrdude -e`, or a flash write without `-D`, on a provisioned part: the
erase takes the platform block, and with it the device's identity.

## Writing a Cortex-M board's signed set

`make flash` and `make boot-flash` write the plain images, and on a board with
`tfw-boot` those do not start: the plain build pins no key and writes no
platform block. The set that starts is `make cortex-m-dk-image`'s, and
`make bench-flash` writes it, on `stm32h573i-dk`, `nucleo-h563zi`,
`frdm-mcxn947` and `rp2350-pico2w`. On the Pico 2 W, held in BOOTSEL:

```sh
make board-record      BOARD=rp2350-pico2w CM_PROBE_SERIAL=<serial>
make cortex-m-dk-image BOARD=rp2350-pico2w
make bench-flash       BOARD=rp2350-pico2w CM_PROBE_SERIAL=<serial>
```

`bench-flash` refuses, before it writes, while `CM_RECORD_DIR` (default
`build/records/`) has no whole record of that board and serial, and prints the
`make board-record` command that takes one. It writes tfw-boot, the
application and the platform block each at its own address, on the Pico 2 W
with `picotool load -v`, and reads each back to compare. It sends nothing
between them, so the user EEPROM stays as it was, and it writes no OTP, option
byte, lock or fuse. The tool of each board and the checks in full are in
[the Cortex-M page](../cortex-m/engineering.md#writing-a-silicon-board-record-first).

## Putting a bench board back

A bench board the project is finished with goes back to its factory state:
the stock bootloader and the fuse and lock bytes its page in
[bench/](bench/) recorded before the first write. This page gives the AVR
route; an ESP32 board restores from its recorded whole-flash image
(`BOARD_RESTORE_IMAGE`, `ESP_PORT`) and a Cortex-M board from its
`make board-record` record, per `mk/board-restore.mk`.

```sh
make board-restore BOARD=atmega2560 BOARD_RESTORE_HEX=<stock bootloader .hex>
```

The hex is not in this tree (the stock bootloaders are GPL); the board's page
says where it comes from. The target refuses a file whose SHA-256 is not the
`FACTORY_BOOT_HEX_SHA256` in the board's `profile.mk`, then writes it through
the same `EESAVE` guard as `boot-flash` (refuse, or `BOOT_EEPROM_RESTORE=1`),
writes `FACTORY_LFUSE`, `FACTORY_EFUSE`, `FACTORY_HFUSE` and `FACTORY_LOCK`,
and reads all four back. A board with no `FACTORY_*` values, or with no
`BOOT_EESAVE_FUSE`/`BOOT_EESAVE_BIT` in its profile, is refused before anything
runs, and so is `BOOT_FIRST_FLASH=1`, which belongs to `boot-flash`. The restore leaves `EESAVE` as the factory had it, unprogrammed.

## Fuses and lock bits

Not here. See `docs/security/fuses-and-lockbits.md` — several of those settings
are irreversible and one of them (`DWEN`) cannot be cleared over ISP once set.

## If it does not respond

| symptom | usual cause |
|---|---|
| `avrdude` cannot sync | wrong `AVRDUDE_BAUD` for that bootloader, or the port is held open by a serial monitor |
| flashes, then nothing on the wire | a watchdog reset loop — `MCUSR` must be cleared and the WDT disarmed in the first instructions, before the C runtime; `src/hal/avr/hal_early.c` does this from `.init3` |
| garbage on the wire | the host's baud does not match `TFW_UART_BAUD`, or the part is running at a different `F_CPU` than the profile says |
| `PING` works, nothing else does | you are talking to a bootloader, not the application |

## What this deliberately does not do

- **No flashing from CI, ever.** No USB, no serial port, no device. A gate that
  needs hardware plugged in fails for reasons unrelated to the change.
- **No custom flashing tool.** `avrdude` is mature, it is what everyone already
  has, and a wrapper around it would be one more thing to be wrong.
