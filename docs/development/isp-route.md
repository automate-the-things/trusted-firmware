# The ISP route on the bench

> **Status: REFERENCE** · Last verified: 2026-12-27

How to write a bench AVR board over ISP, and what each step gives.
Two parts on the bench need an ISP programmer:

- The Nano has no serial bootloader that answers
  ([the probe page](wiznet-probe.md), section Arduino Nano), so
  Optiboot goes in by ISP before anything can be flashed over USB.
- `tfw-boot` can only be installed by ISP
  ([secure boot](../secure-boot/user.md#prerequisites)), and the Mega needs it
  for `ATTEST` evidence: without `tfw-boot` the software tier has no UDS, and
  `ATTEST` answers `TFW_ERR_NOT_PROVISIONED`
  ([the Mega's feature matrix](bench/mega2560.md#feature-matrix), row `ATTEST`
  evidence).

The programmer is a USBasp ([the USBasp path](#the-usbasp-path)). The fallback,
not taken, is for each board to take its turn as the other's programmer,
running the ArduinoISP sketch through its own serial bootloader:

1. **The Mega programs the Nano.** The Mega's stock STK500v2 bootloader works,
   so the Mega runs ArduinoISP and burns Optiboot into the Nano.
2. **The Nano programs the Mega.** With Optiboot in place, the Nano runs
   ArduinoISP and writes `tfw-boot` into the Mega's boot section with
   `make boot-flash`. What that needs is under
   [the next step](#the-next-step-the-nano-programs-the-mega).

Nothing here runs in CI, and nothing is installed on the bench host. The
ArduinoISP programmer is a sketch in flash, which the next `make flash` over
the stock bootloader replaces.

## Toolchain and sources

The toolchain is the one [the probe records](wiznet-probe.md#toolchain): the
same Debian 13 package versions, fetched with `apt-get download` into
user-owned `Dir::State` and `Dir::Cache` and unpacked with `dpkg -x` into
`<toolchain dir>`. The ArduinoISP sketch, the Arduino AVR core it builds against
and the Optiboot image come from two more Debian 13 packages, unpacked into
`<arduino dir>`.

| Package | Version | SHA-256 of the `.deb` |
|---|---|---|
| gcc-avr | 1:14.2.0-2 | `e1c9985199b9329bcb3efd7a720e9f0b82b8705e80efc883945e0f4be6a915fd` |
| binutils-avr | 2.43.50.20250108-1 | `d1b81c9a828371037a22a6daa75d1c88ac22941df2f9d729b2305b57cc940854` |
| avr-libc | 1:2.2.1-1 | `7a5574cd3dad522d72de1304c4e9c15b730b217a7d6a5182c2d7e296ba6b528f` |
| avrdude | 7.1+dfsg-3+b2 | `ec1b94afc3310f864a89be44d314223736747a3375919430e6675b72a14c37dd` |
| libftdi1 | 0.20-4+b2 | `0bf09d33ea3cfe2a1aaf33727006da4384f1065da465cee73c6789dd44451732` |
| libusb-0.1-4 | 2:0.1.12-35+b1 | `dffa6c8ff5cd6d26827110556d5dd2e2461bf3a67823f12da52a3d7b616125b9` |
| libhidapi-libusb0 | 0.14.0-1+b2 | `8c93a8c22bbbe7d6179505372db237aeed5748dfc6b1a9e2f645161d5facb530` |
| libusb-1.0-0 | 2:1.0.28-1 | `bb6467a002915c4ac464aa1b22204907951a30e43bcb86596ebd3539e84458e9` |
| arduino | 2:1.8.19+dfsg1-3 | `43d1fcff40bca92c90a75358bd85eef81d6130946541abe8e4c2fd0bb6c2be5d` |
| arduino-core-avr | 1.8.7+dfsg-1~deb13u1 | `928fdd3bf51582fbf5f78b6e84fd3ccea8b39d10088621a00cc795fc66b2e223` |

| File | From | SHA-256 |
|---|---|---|
| `usr/share/doc/arduino/examples/11.ArduinoISP/ArduinoISP/ArduinoISP.ino` (version 1.18, `SWMAJ`/`SWMIN`) | arduino | `473cc1327885ae1d121ce00ae50b06fcba8254524683ce5bf052cde156bbb3e9` |
| `usr/share/arduino/hardware/arduino/avr/bootloaders/optiboot/optiboot_atmega328.hex` (Optiboot 4.4, `0x7E00`–`0x7FFF`, 510 bytes) | arduino-core-avr | `08a2c8a41e72b567234f1461c0588e203340f2aff50da9090fd06ac150f77786` |

### The fuses Optiboot gives for the ATmega328P at 16 MHz

The package ships no `boards.txt` of Optiboot's own. Optiboot's own fuse values
for the part are its Makefile's `atmega328_isp` target,
`usr/share/arduino/hardware/arduino/avr/bootloaders/optiboot/Makefile`:

| Fuse | Value | Line | Makefile comment |
|---|---|---|---|
| high | `0xDE` | 231 | 512 byte boot, SPIEN |
| low | `0xFF` | 233 | Low power xtal (16MHz) 16KCK/14CK+65ms |
| extended | `0x05` | 235 | 2.7V brownout |

The Arduino core's `boards.txt` entry for the Uno, whose
`bootloader.file` is this same `optiboot/optiboot_atmega328.hex` (line 100),
agrees: `0xFF`, `0xDE`, `0xFD` at lines 95–97. The ATmega328P implements only
bits 2:0 of the extended fuse, so `0x05` and `0xFD` are the same setting.

The core's Nano entry (lines 220–222) gives a high fuse of `0xDA` instead: a
2 KB boot section for the same 512-byte image, the Nano's historical size.
That is not Optiboot's value, and this route does not use it.

The route writes no lock bits. The Makefile's and `boards.txt`'s `lock_bits`
(`0x0F`, which stops SPM from writing the boot section) are left out on
purpose: the next image for the Nano's boot section may be `tfw-boot`.

## The USBasp path

The programmer is a USBasp clone: vendor `16c0`, product `05dc`, strings
`USBasp` and `www.fischl.de`. What it is for, and its limit, is in
[the bench inventory](bench/inventory.md#programmers). The bench host's udev
rule gives it group `dialout`, mode `0660`. avrdude is the 7.1 in the table
above. Every run prints `cannot set sck period; please check for usbasp
firmware update`, because the clone's firmware predates that request. It then
programs at its own default clock, and reads complete through it.

**It cannot address the ATmega2560's low 128 KB**
([why](bench/mega2560.md#the-usbasp-cannot-see-the-low-128-kb)): it reaches the
Mega's boot section, fuses and EEPROM, not an application at `0x00000`.

Before the first write to a board, record its factory state: the bootloader,
the fuse bytes, the lock byte and the EEPROM. The record is on the board's page:
[the Mega 2560](bench/mega2560.md#factory-values), with its
[restore](bench/mega2560.md#restore), and
[the Nano](bench/nano.md#before-the-first-write), whose ISP reads are still to
be taken.

### The stock Mega: read-out and `make boot-flash`

Use a Mega with no Ethernet shield on it: the shield covers the ICSP header the
USBasp needs. The USBasp is on the Mega's ICSP header, and the Mega is on USB
as `<mega port>`. The values below are a factory board's, as it ships.

**0. Signature and fuses.**

```sh
avrdude -c usbasp -P usb -p m2560 -v \
        -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

| | Read |
|---|---|
| Signature | `0x1E9801` (ATmega2560) |
| Low fuse | `0xFF` |
| High fuse | `0xD8` |
| Extended fuse | `0xFD` |
| Lock | `0xCF` |

The high fuse `0xD8` has `BOOTRST` programmed and `BOOTSZ` `00`, which is the
8 KB section at `0x3E000` (`BOOT_BASE` in `boards/atmega2560/profile.mk`).
`EESAVE` is unprogrammed.

**1. The EEPROM, read out before anything is written.**

```sh
avrdude -c usbasp -P usb -p m2560 -U eeprom:r:m2560-eeprom-pre.hex:i
```

Keep the file in a work directory outside the repository: a chip erase with
`EESAVE` unprogrammed takes the EEPROM, and this file is then the only copy.

On a factory board all 4096 bytes read `0xFF`, there is no application, and the
boot section at `0x3E000` holds the STK500v2 bootloader. On a provisioned board
the file holds the platform block at `0x000` and the network block at `0x140`.

**2. What `make boot-flash` writes.**

- `mk/boot.mk`'s `boot-flash` rule, `boot-flash: $(BOOT_FLASH_HEX)`, runs
  `$(ARCH_BOOT_FLASH)`. `BOOT_FLASH_HEX` is `$(BOOT_TARGET).hex` unless it is
  set. `boot-flash-uds` and `boot-provision-uds` run the same recipe on a copy
  of their own.
- `mk/arch/avr.mk` sets `ISP_PROG ?= usbasp` and `ISP_PORT ?= usb`.
  `ARCH_BOOT_FLASH` there writes with
  `$(ARCH_ISP) -v -Uflash:w:$(ARCH_FLASH_IMAGE):i`, where `ARCH_FLASH_IMAGE` is
  that first prerequisite or copy, and `ARCH_ISP` is
  `avrdude -p$(AVRDUDE_PART) -c$(ISP_PROG) -P$(ISP_PORT)`.
  It reads `EESAVE` first and refuses an erase that would take the EEPROM
  (step 3).
- `boards/atmega2560/profile.mk` gives the boot section's size and base, the
  `EESAVE` fuse and bit, the lock bits `make lock-check` wants programmed, and
  the factory fuse and lock values `make board-restore` puts back.
  `boot-flash` writes only `EESAVE` of these.

So it writes no lock bit, and no fuse except `EESAVE` when `BOOT_FIRST_FLASH=1`
asks for it. It passes no `-D`, so avrdude erases the chip first. That erases
the application and the lock bits, and the EEPROM unless `EESAVE` is
programmed.

**3. What `make boot-flash` builds, what it replaces, and when it refuses.**

```sh
make boot-flash BOARD=atmega2560 ISP_PROG=usbasp ISP_PORT=usb
```

With no `BOOT_*` variables it builds the 2560's default row,
`soft:soft:p256-soft:0:0` (`BOOT_TIER`:`BOOT_MEASURE`:`BOOT_SIG`:`BOOT_OTA`:`BOOT_STORE`,
`mk/boot.mk`):

- `BOOT_TIER` soft: the element is the default only on a 4096-byte boot
  section;
- `BOOT_SIG` p256-soft and `BOOT_MEASURE` soft, from the tier;
- `BOOT_OTA` 0, because `BOOT_SIG` is not `atecc608a`;
- `BOOT_STORE` 0.

That row is in `BOOT_SUPPORTED`, so the command builds it and goes on to
avrdude. The write replaces the stock STK500v2 bootloader in the boot section
at `0x3E000`; after it, `make flash` over the serial port has no bootloader to
talk to. Before writing, `ARCH_BOOT_FLASH` reads the high fuse:

- `EESAVE` programmed: it flashes, and the chip erase keeps the EEPROM.
- `EESAVE` unprogrammed, as in the stock Mega's `0xD8`: it refuses and writes
  nothing, unless `BOOT_FIRST_FLASH=1` (write the factory record, program
  `EESAVE` alone, then flash) or `BOOT_EEPROM_RESTORE=1` (save the EEPROM,
  flash, write it back and compare). It refuses the two together.

A row that is not in `BOOT_SUPPORTED` is refused at parse time, before
anything is built, and the error lists the board's supported rows.

| Row (`BOOT_TIER`:`BOOT_MEASURE`:`BOOT_SIG`:`BOOT_OTA`:`BOOT_STORE`) | Variables | In `BOOT_SUPPORTED` |
|---|---|---|
| soft:soft:p256-soft:0:0 | none: the default | yes |
| atecc608a:atecc608a:atecc608a:1:0 | `BOOT_TIER=atecc608a` alone, or with the other three as [hardware enrolment](hardware-enrollment.md#the-commands) sets them | yes |
| soft:soft:ed25519-donna:1:0 | `BOOT_SIG=ed25519-donna BOOT_OTA=1` | no: refused at parse time |
| atecc608a:soft:ed25519-donna:1:0 | `BOOT_TIER=atecc608a BOOT_MEASURE=soft BOOT_SIG=ed25519-donna` | no: refused at parse time |

What to have in place before the write:

- **The element row needs the element.** Until the ATECC608C is fitted and its
  slot map is chosen ([the matrix](../ethernet-transport/engineering.md#matrix)),
  it answers `NOT_PROVISIONED`.
- **Provision the EEPROM first.** A bootloader flashed before provisioning has
  nothing to verify against and stays in recovery
  ([secure boot](../secure-boot/user.md#build-and-flash-a-bootloader)).
- **The STK500v2 bootloader goes.** `boot-flash` replaces the bootloader every
  application flash over USB goes through.
  [Restore](bench/mega2560.md#restore) puts it back.

No `tfw-boot` has been written to the bench Mega
([the feature matrix](bench/mega2560.md#feature-matrix)). `make hw-test` needs
an application on the board, and a stock Mega ships with none.

**Where the rest of the route is.**

1. `make boot-flash` builds the row its own `BOOT_*` variables name: its
   prerequisite is `$(BOOT_FLASH_HEX)`, which is `$(BOOT_TARGET).hex` under
   `BOOT_DIR_OUT` in `mk/boot.mk`, and that path names the row. So it takes
   the same `BOOT_*` variables as `make bootloader`, as
   [cli.md](../secure-boot/cli.md#make-boot-flash--write-tfw-boot-to-the-board)
   and [user.md](../secure-boot/user.md#build-and-flash-a-bootloader) run it.
2. [Hardware enrolment](hardware-enrollment.md#the-commands) provisions
   through the stock bootloader first, then runs `tfw-boot`, then writes the
   signed image over ISP.
3. [user.md](../secure-boot/user.md#install-the-application-under-tfw-boot)
   gives the application's routes once `tfw-boot` is in: ISP after
   `boot-flash`, or over the wire on the `atmega2560`.

### The stock Mega re-provisioned over ISP

This gives a board its two EEPROM blocks over ISP: a new identity, or the one
in another board's EEPROM dump. It does no chip erase and writes no fuse, no
lock bit and no flash over ISP. Two boards given the same dump have the same
serial and MAC, so do not put both on one network.

**The image.** The project's encoder builds both blocks. Set no byte by hand.

```sh
make build/tools/tfwprov
build/tools/tfwprov --bake-eeprom --serial <serial> \
        --bake-netblock --mac <mac> --ip <ip>/24 \
        --gateway 0.0.0.0 --endpoint <endpoint ip>:7020 \
        --out m2560-provision.hex
```

- **The platform block, `0x000`–`0x0BF`.** With no `--pubkey-hash` and no
  `--operator-pubkey`, `tfwprov` bakes its documented all-zero default for both.
- **The network block, `0x140`–`0x15F`** (`tfw.NetConfigAddr`,
  `sdk/go/netcfg.go`): MAC, IP and mask, gateway, endpoint. Over serial,
  `tfwctl netcfg set` writes the same block.

`--bake-eeprom` or `--bake-netblock` alone writes an image of that block only.
The output is Intel hex and leaves `0x0C0`–`0x13F` out.

**The avrdude commands:** read the EEPROM before anything writes, write with
`-D`, then read the EEPROM, the fuses and the lock byte back.

```sh
avrdude -c usbasp -P usb -p m2560 -U eeprom:r:m2560-eeprom-prewrite.hex:i
avrdude -c usbasp -P usb -p m2560 -D -U eeprom:w:m2560-provision.hex:i
avrdude -c usbasp -P usb -p m2560 -U eeprom:r:m2560-eeprom-post-provision.hex:i \
        -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

The result to expect:

- The two blocks read back equal to the image.
- Every byte outside them reads as it did before the write.
- The fuses and the lock byte read as before the write: `0xFF`, `0xD8`, `0xFD`
  and lock `0xCF` on a board with factory fuses.

The bench Mega gave this result with the network block at its earlier address,
`0x0C0`; the write at `0x140` has not run on the board
([the feature matrix](bench/mega2560.md#feature-matrix)).

**Through the firmware.**
[Secure boot](../secure-boot/user.md#build-and-flash-a-bootloader) sends the
application to [flashing](flashing.md). On a board with its stock bootloader,
that is `make flash`, which passes `-D` and writes flash only.

```sh
make flash BOARD=atmega2560 CRYPTO=soft ETH=1 AVRDUDE_PORT=<mega port>
```

Then check the blocks through the application:

- `tfwctl <mega port> caps` answers board `0x02` (atmega2560), protocol 2.0,
  root of trust `software`.
- `tfwctl <mega port> eeprom-read <addr> 8`, at most 8 bytes a command, reads
  the two blocks back equal to the image: the serial is at `0x034` and the MAC
  at `0x146`.

`ATTEST` gives no evidence on this board. Behind a stock bootloader the software
tier has no UDS, so it answers `TFW_ERR_NOT_PROVISIONED`
([the feature matrix](bench/mega2560.md#feature-matrix)).

### The Nano, next

Before the Nano slice:

1. **Move the USBasp to the Nano's ICSP header.** Pin 1 (MISO) is marked by a
   dot or a square pad, at the end opposite the USB socket.
2. **Take the Nano off its Ethernet base.** While the USBasp holds the 328P in
   reset, the Nano's D10 floats, and D10 is the base's Ethernet chip select.
   The chip can then be selected and drive MISO against the 328P. It also
   loads the SPI lines.
3. **Take the USBasp's target-power jumper off** while the Nano is on USB.
   With it on, the USBasp's 5 V would join the Nano's USB supply. The jumper's
   label differs between clones.
4. **Keep the Nano on USB as `<nano port>`.** It powers the Nano, and it is
   the port the check in step 5 flashes over.
5. **The slice itself:**
   - Read the signature and fuses.
   - Erase, and write `optiboot_atmega328.hex` (Optiboot 4.4, SHA-256
     `08a2c8a4…f77786`) with low fuse `0xFF`, high fuse `0xDE` and extended
     fuse `0xFD`. On the 328P, `0xFD` is the Makefile's `0x05` in the
     implemented bits 2:0.
   - Write no lock bit.
   - Check the result by flashing over `<nano port>` with `make flash
     BOARD=atmega328p`. That uses the `arduino` programmer at 115200, from
     `boards/atmega328p/profile.mk`.

### The bench change: the cabling question

The USBasp's target does not answer: avrdude prints `program enable: target does
not answer (0x01)`, and the signature reads `0x000000` under `-F`. Until it
answers, no factory record can be taken, so write nothing.

First find whose RESET the USBasp holds. A USBasp session holds its target's
RESET low, so a board that keeps running during one is not on the cable, or the
cable does not reach its RESET. [The Nano's
page](bench/nano.md#whose-reset-the-usbasp-holds) has the commands and the
bench's reads: neither board on USB stopped.

What software cannot tell, and what the bench has to answer:

1. **Which board is the USBasp's cable on?** Two Arduinos are on USB: the Mega
   (`2341:0042`, with the Ethernet shield) and the CH340 Nano (`1a86:7523`). Is the
   ISP board the Nano, or a third board that is not on USB?
2. **If it is the Nano: the 6-pin header's orientation and seating.** The plug's
   pin 1 (MISO, the cable's marked wire) goes on the Nano ICSP header's pin 1,
   at the dot or square pad, at the end opposite the USB socket, fully down on
   all six pins. A plug turned round gives exactly what was read: MISO on GND
   reads every bit 0, and RESET on VCC never resets the part.
3. **If it is a third board: power to the target.** It has power only from the
   USBasp's target-power jumper (JP1 on the reference design; the label
   differs between clones) or from its own USB cable, never both.
4. **JP3, slow clock: open.** It matters only for a target clocked under about
   1.5 MHz, such as a blank part on its 1 MHz internal clock. An Arduino on its
   16 MHz crystal does not need it.

## The programmer: ArduinoISP on the Mega — fallback path, not taken

### The sketch, changed for the Ethernet shield

The Mega keeps its Ethernet shield. The shield's W5100 chip select is D10,
which is also ArduinoISP's default target reset, and its SD card's chip select
is D4. The shield's SPI lines come from the Mega's ICSP header, which is the
same bus (D50–D52) that ArduinoISP drives to the target. So the sketch is
changed in two ways:

- The target reset moves from D10 to **D22**. No shield uses it, and it is on
  the Mega's double-row header beyond the shield.
- `setup()` drives D10 and D4 high for good, so the W5100 and the SD card stay
  deselected and never drive MISO while the target is programmed.

The Arduino IDE generates prototypes for a sketch. The build below uses plain
`avr-g++`, so the patch declares the three functions the sketch uses before
defining them. It adds no conditional.

```diff
--- ArduinoISP.ino
+++ ArduinoISP.ino
@@ -70,7 +70,11 @@
 // The standard pin configuration.
 #ifndef ARDUINO_HOODLOADER2
 
-  #define RESET     10 // Use pin 10 to reset the target rather than SS
+  // trusted-firmware bench: D10 is the Ethernet shield's W5100 chip select and
+  // D4 its SD card's, so the target reset moves to D22, which no shield uses.
+  #define RESET     22
+  #define SHIELD_CS_ETH 10
+  #define SHIELD_CS_SD  4
   #define LED_HB    9
   #define LED_ERR   8
   #define LED_PMODE 7
@@ -157,6 +161,9 @@
 #define CRC_EOP     0x20 //ok it is a space...
 
 void pulse(int pin, int times);
+void avrisp();
+uint8_t write_flash_pages(int length);
+uint8_t write_eeprom_chunk(unsigned int start, unsigned int length);
 
 #ifdef USE_HARDWARE_SPI
 #include "SPI.h"
@@ -222,6 +229,13 @@
 #endif
 
 void setup() {
+  // Deselect the shield's W5100 and SD card for good, so neither drives MISO
+  // while the target is programmed over the same SPI bus.
+  digitalWrite(SHIELD_CS_ETH, HIGH);
+  pinMode(SHIELD_CS_ETH, OUTPUT);
+  digitalWrite(SHIELD_CS_SD, HIGH);
+  pinMode(SHIELD_CS_SD, OUTPUT);
+
   SERIAL.begin(BAUDRATE);
 
   pinMode(LED_PMODE, OUTPUT);
```

The patch applies with `patch -l`, because the sketch's whitespace mixes tabs
and spaces.

### Build

The sketch and the Arduino core (`cores/arduino`, `variants/mega`,
`libraries/SPI`) are compiled for the Mega with `-Os` and per-function
sections, without LTO:

```sh
cp ArduinoISP.ino ArduinoISP.cpp && patch -l ArduinoISP.cpp arduinoisp-mega.patch
DEFS="-mmcu=atmega2560 -DF_CPU=16000000L -DARDUINO=10819 -DARDUINO_AVR_MEGA2560 -DARDUINO_ARCH_AVR"
INC="-I$AVR/cores/arduino -I$AVR/variants/mega -I$AVR/libraries/SPI/src"
# every cores/arduino/*.c:   avr-gcc -std=gnu11 -Os -g -ffunction-sections -fdata-sections $DEFS $INC -c
# every cores/arduino/*.cpp, SPI.cpp and ArduinoISP.cpp:
#   avr-g++ -std=gnu++11 -fno-exceptions -fno-threadsafe-statics -fpermissive (same flags) -c
# every cores/arduino/*.S:   avr-gcc -x assembler-with-cpp $DEFS $INC -c
avr-gcc -mmcu=atmega2560 -Os -Wl,--gc-sections *.o -o ArduinoISP.elf -lm
avr-objcopy -O ihex -R .eeprom ArduinoISP.elf ArduinoISP.hex
```

`$AVR` is `<arduino dir>/usr/share/arduino/hardware/arduino/avr`. The sketch's
`SPI_CLOCK` (166 kHz) is above `F_CPU / 128`, so it uses the hardware SPI on
D50 (MISO), D51 (MOSI) and D52 (SCK), at 125 kHz.

The patched `ArduinoISP.cpp` has SHA-256
`4151e5e00c8f338daf702e38bec03f4128dfb0c3283c039a792ee3554e888a6a`. A different
hash means a different sketch or a patch that did not apply whole.

### Flash and check

Flash it through the Mega's stock bootloader; avrdude verifies the write:

```sh
avrdude -v -c wiring -p m2560 -b 115200 -P <mega port> -D -U flash:w:ArduinoISP.hex:i
```

A bootloader flash with `-D` does not touch the EEPROM. To check that, read the
platform and network blocks with `tfwctl eeprom-read` before this flash and
again after the restore, and compare them. The restore is the application,
flashed back with `make flash` ([flashing](flashing.md)).

Then the programmer check, with no target wired:

```sh
avrdude -c stk500v1 -b 19200 -P <mega port> -p m328p
```

1. **On a freshly opened port: a sync error,** `not in sync: resp=0x00` ten
   times. Opening the port makes the 16U2 pulse the Mega's reset, and the
   Mega's bootloader, not ArduinoISP, is running when avrdude sends its sync
   bytes.
2. **After `stty -F <mega port> -hupcl` and a 3-second wait: the programmer
   answers.** avrdude reports `AVR device initialized and ready to accept
   instructions`, then `device signature = 0x000000` and `Invalid device
   signature`, which is what no target looks like. `-hupcl` leaves DTR
   asserted when a program closes the port, so the next open makes no DTR
   edge and the Mega is not reset. The `stty` call itself resets the Mega
   once; the wait lets ArduinoISP start.

So the auto-reset is real, and `-hupcl` clears it without hardware. The 10 µF
capacitor on the Mega's RESET is **not** fitted. It would also stop the Mega's
own bootloader from being reached, which the restore
needs.

## Wiring: the Mega programs the Nano

Part of the ArduinoISP route: a fallback path, not taken.

This is wired with both boards on their USB cables. Nothing is written
to the Nano before it is done.

1. **Mega D50 (MISO) → Nano ICSP pin 1 (MISO).** The same net as the Nano's D12.
2. **Mega D51 (MOSI) → Nano ICSP pin 4 (MOSI).** The same net as the Nano's D11.
3. **Mega D52 (SCK) → Nano ICSP pin 3 (SCK).** The same net as the Nano's D13.
4. **Mega D22 (target reset) → Nano ICSP pin 5 (RESET).** The same net as the
   Nano's RST pin.
5. **Mega GND → Nano ICSP pin 6 (GND).**
6. **5 V: not connected.** The Nano stays on its USB cable, which powers it, and
   a wire from the Mega's 5 V would join two USB supplies. If the Nano is ever
   taken off USB for this, connect Mega 5V → Nano ICSP pin 2 (VCC) instead.
7. **No capacitor** on the Mega's RESET. `stty -hupcl` handles the
   auto-reset ([flash and check](#flash-and-check), step 2).
8. **The Mega's Ethernet shield stays on.** The patched sketch holds the W5100
   (D10) and the SD card (D4) deselected and resets the target from D22. The
   Mega's ICSP header is under the shield, so take D50, D51, D52, D22 and GND
   from the Mega's double-row header beyond the shield: D22 is at the 5 V end,
   D50–D52 and GND are at the far end.
9. **The Nano comes off its Ethernet base.** While the Nano is held in reset
   its D10 floats, so the base's Ethernet chip can be selected and drive MISO
   against the 328P during programming, and the chip loads the SPI lines. The
   Nano stays plugged into USB as `<nano port>`.

The Nano's ICSP header is the 2×3 header at the end opposite the USB socket.
Pin 1 (MISO) is marked with a dot or a square pad; the labelled pins in each
item carry the same nets and are the safer choice if the marking is unclear.

## Burning Optiboot into the Nano

Part of the ArduinoISP route: a fallback path, not taken.

Not run: it needs the wiring above. The commands, each preceded by
`stty -F <mega port> -hupcl` and a 3-second wait:

```sh
avrdude -c stk500v1 -b 19200 -P <mega port> -p m328p \
        -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
avrdude -c stk500v1 -b 19200 -P <mega port> -p m328p -e \
        -U lfuse:w:0xFF:m -U hfuse:w:0xDE:m -U efuse:w:0x05:m \
        -U flash:w:optiboot_atmega328.hex:i
```

`-e` erases the flash, clears any lock bits the part holds (it writes none),
and erases the EEPROM unless the part's current high fuse has EESAVE
programmed. The Nano's EEPROM holds the previous application's data, which is
free to lose.

## The next step: the Nano programs the Mega

Part of the ArduinoISP route: a fallback path, not taken.

Check these before starting:

- **Wiring.** The Nano, off its base and on USB, runs the stock ArduinoISP
  (reset on D10, which is free once the base is off). The Mega's Ethernet
  shield comes off so its ICSP header is reachable and its W5100 is off the
  bus while the Mega is held in reset (its D10 floats then). Nano D12 → Mega
  ICSP pin 1 (MISO), D11 → pin 4 (MOSI), D13 → pin 3 (SCK), D10 → pin 5
  (RESET), GND → pin 6; no 5 V wire while both boards are on USB. The Nano's
  CH340 resets it on open the same way, and `stty -hupcl` clears it the same
  way.
- **`make boot-flash` passes no baud.** `ARCH_ISP` in `mk/arch/avr.mk`, which
  every avrdude call of `ARCH_BOOT_FLASH` runs, is
  `avrdude -p$(AVRDUDE_PART) -c$(ISP_PROG) -P$(ISP_PORT)` with no `-b`, and ArduinoISP talks at
  19200, not avrdude's 115200 default. Either `make boot-flash` gains a baud variable
  or the run passes `ISP_PROG='stk500v1 -b19200'`.
- **`make boot-flash` refuses to erase the Mega's EEPROM.** Without `-D`
  avrdude erases the chip first, and with EESAVE unprogrammed (the Mega's
  stock high fuse `0xD8`) that erase takes the EEPROM, so boot-flash reads
  EESAVE first and refuses (`ARCH_BOOT_FLASH` in `mk/arch/avr.mk`). The
  platform block at `0x000` and the network block at `0x140` would be lost.
  Run with `BOOT_FIRST_FLASH=1`, which writes a factory record and then
  programs EESAVE alone, or with `BOOT_EEPROM_RESTORE=1`, which saves the
  EEPROM and writes it back after the flash: a fuse decision for that run.
