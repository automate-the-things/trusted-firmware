# Bench board: Arduino Nano (ATmega328P, CH340)

> **Status: REFERENCE** · Last verified: 2026-12-24

SPEC row: `ethernet-transport`. The board is `boards/atmega328p/`.

The factory record for the bench Nano. The record is not complete: the
signature, the fuses, the lock byte, the flash and the EEPROM need an ISP read,
and no ISP read has answered. Nothing has been written to the Nano. Write
nothing until the record is finished, with the USBasp on the Nano's ICSP header
([the Nano, next](../isp-route.md#the-nano-next)).

| | |
|---|---|
| Board | Arduino Nano clone, USB through a CH340 (`1a86:7523`), `<nano-port>` on the bench host |
| MCU | ATmega328P, expected from the board ([the probe page](../wiznet-probe.md#arduino-nano-atmega328p)). Not confirmed: the signature has not been read |
| Programmer | USBasp (`16c0:05dc`), on the Nano's ICSP header |
| Toolchain | avrdude 7.1, version and package hashes in [the ISP route](../isp-route.md#toolchain-and-sources) |

## Factory values

| | Value | Why |
|---|---|---|
| Signature | not read | needs ISP or a bootloader that answers |
| Low, high, extended fuse | **not readable without ISP** | no ISP read has answered: [whose RESET the USBasp holds](#whose-reset-the-usbasp-holds) |
| Lock | **not readable without ISP** | the same |
| Bootloader | **none answers** | [the serial port](#what-the-serial-port-answers) |

## What the serial port answers

The serial route gives no signature, fuse, flash or EEPROM record. Every run
passes `-n` and no `-U`, so nothing is written. avrdude pulses DTR before each
attempt.

```sh
avrdude -n -c arduino  -P <nano-port> -b 115200 -p m328p
avrdude -n -c arduino  -P <nano-port> -b 57600  -p m328p
avrdude -n -c stk500v1 -P <nano-port> -b 19200  -p m328p
avrdude -n -c stk500v2 -P <nano-port> -b 115200 -p m328p
stty -F <nano-port> hupcl    # then the first run again: the same answer
```

| Programmer, baud | Answer |
|---|---|
| `arduino` (Optiboot), 115200 | `not in sync: resp=0x4d`; on the Ethernet base the first of the ten answers is `resp=0x00` |
| `arduino` (ATmegaBOOT), 57600 | `not in sync: resp=0x80`; on the Ethernet base the first of the ten answers is `resp=0x00` |
| `stk500v1`, 19200 | `resp=0x00`, ten times |
| `stk500v2`, 115200 | timeouts |

`0x4d` is the `M` of the resident sketch's `macByte1` line, and `0x80` is that
115200 output read at 57600. The sketch, a dosing controller, sends its first
byte about 72 ms after a DTR reset, too early for an Arduino bootloader to have
waited for a sync. So either no bootloader is in the boot section or `BOOTRST`
is unprogrammed; the ISP read tells which.

## Before the first write

Read these over ISP and add them to this page before anything is written:

```sh
avrdude -c usbasp -P usb -p m328p -U signature:r:-:h \
        -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
avrdude -c usbasp -P usb -p m328p -U flash:r:nano-flash-factory.bin:r \
        -U eeprom:r:nano-eeprom-factory.bin:r
```

The USBasp reaches all of the 328P's 32 KB; its limit is
[the Mega's low 128 KB](mega2560.md#the-usbasp-cannot-see-the-low-128-kb). The
flash read is the resident sketch, which is free to erase. It is recorded only
so a restore can tell what was there.

## Whose RESET the USBasp holds

The USBasp's target does not answer: with `-p m328p -n` and with
`-p m2560 -n`, avrdude prints `cannot set sck period`, then `program enable:
target does not answer (0x01)`, and with `-F` the signature reads `0x000000`.
This check tells whether the cable reaches a board that is on USB. It is read
only.

An avrdude session on the USBasp drives the target's RESET low from its
connect request until it quits. `-F` keeps the session open past the failed
program enable, and terminal mode holds it open until `quit`:

```sh
(sleep 12; echo quit) | avrdude -c usbasp -P usb -p m328p -n -F -t
(sleep 10; echo quit) | avrdude -c usbasp -P usb -p m2560 -n -F -t
```

During the session, reset the Nano by DTR and listen on `<nano-port>` at
115200, and run `avrdude -c wiring -P <mega-port> -b 115200 -p m2560 -n` for
the Mega. A part held in reset runs nothing, so a board that answers is not
held.

| During the session | Answer |
|---|---|
| `<nano-port>` | The sketch's output after every reset |
| `<mega-port>` | The bootloader, signature `0x1E9801` |

So the USBasp's RESET line reaches neither board. Software cannot tell the two
remaining cases apart:

1. **The cable is on the Nano, or the Mega, and does not reach its RESET.** A
   6-pin plug turned round fits the readings: the USBasp's MISO lands on the
   target's GND, so every bit reads 0 (`0x000000`), and its RESET lands on the
   target's VCC. A plug that is not fully seated fits them as well.
2. **The target is a third board on the USBasp alone.** It is then powered only
   if the USBasp's target-power jumper is on. An unpowered target also reads
   `0x000000`.

What to check on the bench, with the plug's orientation, the target's power and
the slow-clock jumper (JP3), is in
[the cabling question](../isp-route.md#the-bench-change-the-cabling-question).

## tfw-boot on this board

`BOOT_SUPPORTED` in `mk/boot.mk` has one 328P row,
`atmega328p:atecc608a:atecc608a:atecc608a:0:0`, which needs the ATECC608C. The
soft row is 4030 bytes over the 4 KB section and is not a row. The element is
never required, and the 328P's tfw-boot is element-only, so without the element
no tfw-boot build can be flashed here.
