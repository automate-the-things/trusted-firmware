# Device provisioning — user guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

This is a bench procedure: physical access to the part, on a jig, never over
the network. Read this whole page before running anything on hardware you
care about — several steps below cannot be undone.

## Before you start

- **Practice on a spare part first.** This is the documented procedure, not a
  precaution: `tfwprov --commit` locks the secure element, and a locked element
  has no erase, no reset, and no factory unlock. On a part with no element it
  burns an eFuse key, which is as final.
- An ESP32 of the `hmac-p256` tier has no secure element, no template and no
  ISP step: go to [its own task](#task-provision-an-efuse-uds-part). The rest
  of this list is for an AVR board with a secure element.
- Have your own reviewed provisioning template ready (see
  [`api.md`](api.md) for the format). The template is what the part is checked
  against; a wrong template on `--commit` bricks the part. The committed
  `sdk/go/templates/atecc608a-dice.conf` holds placeholder blocks and CRCs: it
  shows the format and must never be committed to a part.
- Know your serial port (`<port>` below) and have an ISP programmer: the
  record, the EEPROM, the fuses, `tfw-boot`, the production application and
  the lock bits all go over ISP.

## Task: provision a new part

The steps run in this order, and each needs the state the one before leaves.
Steps 1 and 2 write over ISP. Steps 3 to 7 run through the board's stock
serial bootloader. Step 8 erases it and installs `tfw-boot` and the signed
production application over ISP. Step 9 locks the part.

**Choose the programmer first, and use the same one in every ISP command.**
`<isp-prog>` below is its avrdude name (`-c`, `ISP_PROG`) and `<isp-port>` its
port (`-P`, `ISP_PORT`); `<port>` is the board's serial port. `usb` does not
say which programmer: with two of the same kind attached, avrdude picks one
itself, and it can be the one on another board. Attach one matching programmer,
or name the port with the programmer's serial number. The factory record, the
fuses, the UDS and the lock bits then all belong to one part.

**Before step 1, record the part as it arrived.** Nothing in the procedure
takes this record for you: `make board-record` has no AVR recipe, and by step
8 the part has already been written. Read every fuse byte, the lock byte, the
EEPROM and the flash over ISP, before any write:

```sh
avrdude -c <isp-prog> -P <isp-port> -p <part> \
        -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h \
        -U lock:r:-:h -U eeprom:r:factory.eeprom.bin:r -U flash:r:factory.flash.bin:r
```

Keep the four bytes it prints and the two files with the part's paperwork.
The bytes are the `FACTORY_LFUSE`, `FACTORY_HFUSE`, `FACTORY_EFUSE` and
`FACTORY_LOCK` lines `make board-restore` reads from the board's `profile.mk`
(`mk/board-restore.mk`). A part with no record cannot be put back as it was.

1. **Bake the platform-reserved EEPROM block, before anything is flashed.**
   The device serial has no wire command that writes it — `src/caps/
   storage.c`'s refusal of the reserved region is absolute — so it goes into
   a `.eep` image here and is flashed alongside the fuses below.

   **Use an ISP programmer.** `tfw-boot` has no EEPROM-write command, and the
   application refuses this region over the wire, so on this production path
   ISP is the only supported route. A bench board with no ISP to hand has the
   bake image, below: it goes through the bootloader's flash write and checks
   the block on the part.

   Do not trust avrdude's verification of an EEPROM write through a stock
   serial bootloader. On a real Mega 2560 with the factory STK500v2
   bootloader, `avrdude -c wiring ... -U eeprom:w:platform.eep:i` writes the
   block correctly, then reports a verification mismatch. The bootloader reads
   EEPROM back from twice the address it was asked for, so avrdude compares
   the wrong bytes. A failed verify there is not proof of a bad write, and a
   readback through the same bootloader is not proof of a good one. Check the
   block on the part. The [engineering notes](engineering.md) give the
   evidence.

   ```sh
   tfwprov --bake-eeprom --serial <16-byte hex> --out platform.eep
   avrdude -c <isp-prog> -P <isp-port> -p <part> -D -U eeprom:w:platform.eep:i
   ```

   Keep `-D`: without it avrdude may chip-erase the part first, and the stock
   bootloader step 3 flashes through goes with the flash.

   `--pubkey-hash` is also this step's job on `BOOT_SIG=ed25519-donna`
   (software-verify) builds; it is ignored on the element tier and may be
   omitted there. `--operator-pubkey` is this step's job for the
   `AUTH_CHALLENGE`/`AUTH_RESPONSE` session —
   omit it on a build without that session (soft tier, `CRYPTO=none`, the ATmega328P), where nothing ever reads
   the field. See [`cli.md`](cli.md).
   On the ESP32-P4 the key also needs a tag made on the part: bake it with
   `make esp32-build ... OPERATOR_PUBKEY=<hex>`, start the `PROVISION=1` image
   once, then flash the production image
   ([the board's steps](../boards/esp32p4-provisioning.md#the-operator-key)).

   An Ethernet board (`ETH=1`) also needs its network block at `0x140`
   (`TFW_NETCFG_ADDR`), right after tfw-boot's reserved EEPROM. `--bake-netblock` encodes it with the SDK's
   `NetConfig` encoder, and given with `--bake-eeprom` it writes both blocks as
   one image of two runs, `[0x000, 0x0C0)` and `[0x140, 0x160)`:

   ```sh
   tfwprov --bake-eeprom --serial <16-byte hex> \
           --bake-netblock --mac <mac> --ip 198.51.100.22/24 \
           --gateway 0.0.0.0 --endpoint 198.51.100.1:7020 --out platform.eep
   avrdude -c <isp-prog> -P <isp-port> -p <part> -D -U eeprom:w:platform.eep:i
   ```

   `--bake-netblock` alone writes only `[0x140, 0x160)`, for a part whose
   platform block is already right. A running device can also take the block
   over serial (`tfwctl netcfg set`, or `WriteNetConfig` from Go); see
   [../ethernet-transport/user.md](../ethernet-transport/user.md).

2. **Set fuses.** `EESAVE` programmed, so the chip erase `make boot-flash`
   does in step 8 keeps this EEPROM ([../secure-boot/cli.md](../secure-boot/cli.md)).
   Without it `boot-flash` refuses to erase. The stock bootloader stays in
   place until step 8: step 3 flashes through it.

   Then `BOOTRST` and `BOOTSZ` programmed, `BODLEVEL` enabled, `DWEN`
   unprogrammed, with an `hfuse` value that keeps `EESAVE` programmed. Do this
   before flashing anything else — see "Why these fuses" below for `BODLEVEL`
   in particular.

   ```sh
   avrdude -c <isp-prog> -P <isp-port> -p <part> \
           -U lfuse:w:...:m -U hfuse:w:...:m -U efuse:w:...:m
   ```

3. **Flash a provisioning image.** `PROVISION=1` compiles in the seven
   provisioning command handlers that a production image never carries.

   ```sh
   make BOARD=atmega328p CRYPTO=atecc608a PROVISION=1 firmware
   make BOARD=atmega328p CRYPTO=atecc608a PROVISION=1 flash
   ```

   `flash` writes the build its own variables name, through the board's
   `arduino` programmer. Give it `PROVISION=1` too: without it, it builds and
   writes the production image, which has no provisioning handler, and the
   `tfwprov` steps that follow cannot work.

4. **Plan, and read nothing wrong yet.**

   ```sh
   tfwprov --dry-run --config <your-template>.conf <port>
   ```

   Read the printed plan. If the element reports a zone already locked, stop —
   see "If the part is already provisioned" below.

5. **Commit, on the spare part first.**

   **Do not commit `sdk/go/templates/atecc608a-dice.conf` to a part.** Its
   `block2`, `block3` and both lock CRCs are placeholders that encode no slot
   policy, and `--commit` writes the blocks of an unlocked part before it
   locks them (`sdk/go/templates/atecc608a-dice.conf`). Commit only your own
   reviewed template. The locks cannot be undone.

   ```sh
   tfwprov --commit --yes-i-mean-it --config <your-template>.conf <port>
   ```

   Every flag goes before the port. A flag after it is not read: `tfwprov`
   prints its usage, exits 2 and writes nothing.

   This writes the config blocks, locks the config zone, generates the
   DeviceID key, seeds the UDS from the element's own randomness, and locks
   the data zone. **Write down the DeviceID public key it prints** — this
   part cannot report it again through any command that also generates one,
   and the printed record is what makes the device's identity provable later.

6. **Verify.** Not a formality — `--commit` reports what the element
   acknowledged; `--verify` reads back what the element actually holds, and on
   a part that cannot be unlocked those can disagree.

   ```sh
   tfwprov --verify --config <your-template>.conf <port>
   ```

7. **Write the image public key into element slot 2, while the provisioning
   image still runs.** The element tier of `tfw-boot` verifies every image
   against the key in slot 2 (`boot/verify/verify_atecc608a.c`), and
   `--commit` does not write it. Without it `tfw-boot` starts no application.
   `PROV_WRITE_PUBKEY` is a provisioning command: the production image refuses
   it, and step 8 erases the provisioning image.

   ```sh
   tfwprov --write-pubkey <image-key-file> --slot 2 <port>
   ```

   The file holds the image-signing public key go-xkms signs with: the raw
   64-byte X||Y, or a PEM `PUBLIC KEY`. A private key is refused. `tfwprov`
   fails unless the slot reads back as the key. The firmware refuses the write
   with `TFW_ERR_BAD_STATE` while the config zone is unlocked, and with
   `TFW_ERR_PROTECTED_REGION` when slot 2's SlotLocked bit is clear
   (`src/caps/provision_atecc.c`). Step 5 has already locked the data zone;
   whether the element still takes a write into slot 2 then is set by slot 2's
   write configuration in your template. Check it before step 5.

8. **Install `tfw-boot` and the signed production application, now that the
   element holds its keys.** Follow the order in
   [../secure-boot/user.md](../secure-boot/user.md) ("Build and flash a
   bootloader", then "Install the application under tfw-boot").

   ```sh
   make boot-flash BOARD=atmega328p BOOT_TIER=atecc608a \
        BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=0 \
        ISP_PROG=<isp-prog> ISP_PORT=<isp-port>
   ```

   `boot-flash` reads the `EESAVE` fuse step 2 programmed, chip-erases the
   part and writes `tfw-boot` (`mk/arch/avr.mk`). The erase keeps the EEPROM
   and takes the stock bootloader and the provisioning image with it. It takes
   no factory record: that is the record you made before step 1. The `BOOT_*`
   row for another board is in [../secure-boot/cli.md](../secure-boot/cli.md)'s
   table.

   **On a soft root**, `tfw-boot` with `BOOT_TIER=soft`, the UDS and the image
   public key are in the boot section and not in an element. Steps 3 to 7 are
   the element's and do not apply. Install `tfw-boot` with
   `boot-provision-uds` in place of `boot-flash`:

   ```sh
   make boot-provision-uds BOARD=atmega2560 CRYPTO=soft \
        BOOT_PUBKEY=<image-pub.pem> BENCH_PUBKEY=<bench-pub.pem> \
        ISP_PROG=<isp-prog> ISP_PORT=<isp-port>
   ```

   `BOOT_PUBKEY` is the image-signing public key as one PEM `PUBLIC KEY`. A
   private key is refused, and so is the bench key's public half: give the key
   go-xkms signs with. `BENCH_PUBKEY` is that public half, in the same form, and
   the target stops without it. Make it once on the bench and copy it to the
   host that provisions; the private half stays on the bench:

   ```sh
   openssl pkey -in <bench-key.pem> -pubout -out <bench-pub.pem>
   ```

   Where the bench key itself is on this host, at `BENCH_KEY`, `BOOT_PUBKEY` is
   compared with it too.

   The programmer must be on this host. A network `ISP_PORT` (`net:...`) is
   refused, because it would send the UDS over the network.

   The target then reads the lock byte and prints it. It draws and writes
   nothing when `LB1` or `LB2` is programmed, or when the byte cannot be read:
   a locked part already holds its UDS, and the erase would take it. No switch
   overrides this. The boot lock bits alone do not stop it, because the
   ATmega2560 ships with `BLB1` programmed (`0xCF`).

   The target draws 32 bytes from the host's random source, puts them and the
   key into a private temporary copy of the release `tfw-boot`, and has
   `boot-flash` write it with every check `boot-flash` makes. If avrdude's
   verification fails, the byte values it prints are replaced by `0x??`. The
   target then reads the `EESAVE` fuse back and fails unless it is programmed,
   so `BOOT_EEPROM_RESTORE=1` cannot finish a part without it. The copy is
   deleted whether the write passes or fails. A run killed outright (`kill -9`,
   a power cut) cannot delete it, so it is in memory under `/dev/shm` where the
   host has that and `TMPDIR` is unset, and otherwise you must delete the
   `tfw-uds.*` directory such a run leaves in `TMPDIR` or `/tmp`. The UDS is
   never printed or kept; only the image's SHA-256 is printed. Until the part is
   locked, a second run draws a new UDS and so gives it a new identity.

   A board with no soft-root row in `BOOT_SUPPORTED` (`mk/boot.mk`) is
   refused: the ATmega328P and ATmega32U4 are element tier only. So is a board
   where nothing can tell whether the part is locked: an AVR board whose
   profile names no `LB1` and `LB2` in `BOOT_LOCK_PROGRAMMED`, and every
   Cortex-M board. Each Cortex-M board is refused with its own reason, listed
   in [`fuses-and-lockbits.md`](../security/fuses-and-lockbits.md), "The
   protection, per Cortex-M board".
   The target writes no lock bit. Until step 9 is done and the
   `make lock-check` line the target prints passes, a programmer can read the
   UDS and the part is not provisioned.

   Then write the production application, over ISP, into the blank region the
   erase left. `make flash` cannot do this: its `arduino` programmer needs the
   stock bootloader, which is gone, and the 328P's `BOOT_OTA=0` tfw-boot takes
   no image over serial. `tfw-boot` boots only a signed image, and `make
   firmware` writes no trailer, so seal the image first (`mk/suit.mk`; go-xkms
   signs the to-be-signed bytes):

   ```sh
   make image-tbs BOARD=atmega328p CRYPTO=atecc608a IMAGE_VERSION=<n>
   make image-seal BOARD=atmega328p CRYPTO=atecc608a IMAGE_SIG=<file>
   avrdude -c <isp-prog> -P <isp-port> -p m328p -D -U flash:w:<image>.region:r
   ```

   On the soft root above, for the same board and tier:

   ```sh
   make image-tbs BOARD=atmega2560 CRYPTO=soft IMAGE_VERSION=<n>
   make image-seal BOARD=atmega2560 CRYPTO=soft IMAGE_SIG=<file>
   avrdude -c <isp-prog> -P <isp-port> -p m2560 -D -U flash:w:<image>.region:r
   ```

   `<image>.region` is the application-region file `image-seal` prints.
   `<part>` in step 9 is the same `-p` name.

   The provisioning image must never ship. It is what makes re-provisioning
   possible, and a fielded device must not have that capability. After this
   step the part holds `tfw-boot` and the production application only.

9. **Lock bits, only now.** Locking before step 6 passes means a bad
   provisioning attempt is now also undiagnosable — lock bits block the ISP
   reads `--verify`'s equivalent debugging would need. Locking before the
   production application is written leaves no way to write it: the lock bits
   stop ISP writes, and only a chip erase clears them.

   ```sh
   avrdude -c <isp-prog> -P <isp-port> -p <part> -U lock:w:0x0C:m
   ```

   Then read them back. `make lock-check` reads the lock byte over ISP and
   refuses to call the part provisioned unless every bit the board's profile
   names (`BOOT_LOCK_PROGRAMMED`) reads programmed, naming each that does not.
   It writes nothing. Until it passes the part is not provisioned: its UDS is
   not locked. A board whose profile names no bit is refused, never passed.

   ```sh
   make lock-check BOARD=<board> ISP_PROG=<isp-prog> ISP_PORT=<isp-port>
   ```

   Name the programmer that wrote the part: the defaults are `usbasp` and
   `usb`. `boot-provision-uds` prints this line with the ones it used.

Full flag reference: [`cli.md`](cli.md). Wire-level detail: [`api.md`](api.md).

## Task: provision an eFuse-UDS part

For a part of the ESP32's `hmac-p256` tier. Its UDS is an eFuse key that the
part draws and burns itself, and its DeviceID key is derived from it. There is
no template: `--config` is refused.

The part must be running a provisioning image (`PROVISION=1`) of the
`hmac-p256` tier
([`../esp32-p4/architecture.md`](../esp32-p4/architecture.md), section 2.4).

1. **Plan.** This only reads.

   ```sh
   tfwprov --dry-run <port>
   ```

   The first line must read
   `tier      eFuse UDS, or a secure element whose older firmware answers UNSUPPORTED`.
   If the part has a secure element, stop: its provisioning image is too old,
   and this task is not for it. The plan says that the part holds no UDS, or
   that it holds a DeviceID key. If it holds one, stop: see "If the part is
   already provisioned" below.

2. **Commit, on a spare part first.** This burns an eFuse key block. **It
   cannot be undone, and the part takes no second UDS.**

   ```sh
   tfwprov --commit --yes-i-mean-it [--record device.json] <port>
   ```

   It prints the DeviceID public key: record it. With `--record`, the key is
   joined to the record `tfwprov --bake-eeprom --record` started, and a missing
   record is refused before anything is burned.

   If the run ends with an error, do not assume the part is still empty: run
   `--dry-run` and read what it holds. If it holds a DeviceID key, the burn
   took; continue with step 3, which joins the key to the record. If it holds
   no UDS, the error names why the burn failed.

3. **Verify.**

   ```sh
   tfwprov --verify [--record device.json] <port>
   ```

   It passes when the part holds a DeviceID key that is a valid P-256 point,
   and prints the key. With `--record` it also fails when the record names
   another key.

4. **Replace the provisioning image with the production image.** The
   provisioning image must never ship. The UDS stays in the part, and the
   production image derives the same DeviceID key from it.

## Task: bake the block on a bench board through its stock bootloader

For a development board that still runs its stock serial bootloader — an Uno,
a Nano, a Mega 2560 — and no ISP programmer on the desk. **A bench path only.**
It works because a stock bootloader flashes arbitrary code, and whoever can do
that already owns the part. A production part runs `tfw-boot`, which takes
signed images only; the bake image is never signed with a vendor key, so it
cannot reach one. Fuses and lock bits still need ISP.

1. **Build the bake image for the board and serial.** It carries exactly the
   block `tfwprov --bake-eeprom` writes for the same flags.

   ```sh
   make platform-bake BOARD=atmega2560 SERIAL=<16-byte hex> \
        [PUBKEY_HASH=<32-byte hex>] [OPERATOR_PUBKEY=<64-byte hex>]
   ```

2. **Flash it through the bootloader, and watch the port.**

   ```sh
   make platform-bake-flash BOARD=atmega2560 SERIAL=<16-byte hex> AVRDUDE_PORT=<dev>
   ```

   On boot it prints one line at the board's baud (115200 on the Uno, Nano
   and Mega) and halts:

   ```
   platform-bake board=atmega2560 serial=<32 hex digits> result=baked
   ```

   | `result=` | What it means | What to do |
   |---|---|---|
   | `baked` | the region was blank, torn or failed its CRC; the block was written, read back and parsed | flash the application |
   | `already` | the region already holds this exact block; nothing was written | flash the application |
   | `refused` | the region holds a **different** valid block; nothing was written | stop — this part already has an identity, and replacing it is not a bench decision (`include/tfw/boot.h`) |
   | `readback-failed` | the write did not read back as the block | do not use the part's identity; retry once, then suspect the supply or the EEPROM |

   Opening the port resets most of these boards through DTR, which runs the
   image again. A second line reading `already` after `baked` is that rerun,
   not a fault.

3. **Flash the application over it.** `make flash` passes `-D`, so avrdude does
   not chip-erase and the EEPROM keeps the block.

   ```sh
   make BOARD=atmega2560 firmware
   make BOARD=atmega2560 flash AVRDUDE_PORT=<dev>
   ```

The image writes only `[0x000, 0x0C0)`; the rest of the EEPROM is never
touched. The application's own `EEPROM_WRITE` refusal of the region is the
same as ever — the bake image is a separate image, and no part of it links into
the application.

## Why these fuses matter

| Setting | Why it is load-bearing |
|---|---|
| `BODLEVEL` (brown-out detection) | an EEPROM write on a sagging supply corrupts rather than fails, and this EEPROM holds the platform block: the update trial's state, the device serial, the operator public key and, on the software tier, the rollback floor (`include/tfw/boot.h`). It holds no secret. With BOD enabled the part halts below the voltage threshold instead of writing garbage. This is a security setting here, not a reliability one. |
| `DWEN` (debugWIRE) | debugWIRE reads SRAM directly and defeats every lock bit below it. It must stay unprogrammed, and — the trap — it can only be cleared over debugWIRE or high-voltage programming once set, never over ISP. A part shipped with `DWEN` on and lock bits set has an open debug channel nobody can close over ISP. |
| Lock bits (`BLB0`/`BLB1`/`LB`) | they stop **external** access only — ISP, JTAG, debugWIRE, high-voltage programming. They do **not** constrain application code at all. A firmware bug that exposes "read any flash address" gives away everything the lock bits were protecting, and no fuse setting prevents that. |

Full detail and the complete fuse table: `docs/security/fuses-and-lockbits.md`.

## If the part is already provisioned

`tfwprov --dry-run` reads the part's state and says what `--commit` will do
(`sdk/go/cmd/tfwprov/steps.go`, `uds.go`). A locked zone has no erase and no
reset, and a burned UDS cannot be replaced.

- `--commit` refuses a part whose data zone is locked. Treat it as either
  already correctly provisioned (run `--verify` to confirm) or as scrap.
- With only the config zone locked, `--commit` skips the config steps and
  continues at the DeviceID key under the configuration already there: it
  generates the key, seeds the UDS and locks the data zone. The new key
  replaces any DeviceID key an unfinished run made: discard a point that run
  printed, and record the one the finishing run prints. `tfwprov` cannot tell
  whether an earlier run made a key or seeded the UDS. Check the
  configuration first: `--verify` does not read config blocks 2 and 3
  (`runVerify`, `sdk/go/cmd/tfwprov/steps.go`).
- `--commit` refuses an eFuse-UDS part that holds a UDS, before it burns
  anything, and prints the part's DeviceID key. That key is the part's for
  good. If its record has no key yet, `--verify --record device.json` joins
  it.

## Decommissioning a device

A locked secure element **cannot be unlocked**. Decommissioning does not
reclaim the part — the element retires with the board it is soldered to.
Decommissioning means: revoke the DeviceID certificate and delete the registry
record (both in go-trusted-platform — see below), and chip-erase the part
where the MCU allows it. Nobody should plan around getting the element back.

## What happens after provisioning

Provisioning gives the device a key, nothing more. Turning that key into a
certificate — enrollment, over ACME `device-attest-01` — and everything about
the device registry or fleet policy is go-trusted-platform's job, not this
repo's. See that project's documentation; a gap there is not something to work
around here.
