# Bench board: NXP FRDM-IMX95-PRO (i.MX 95, row #428)

> **Status: REFERENCE** · Last verified: 2026-12-24

SPEC row: `imx95`. The board is `boards/frdm-imx95-m7/`.

How to work an FRDM-IMX95-PRO on a bench: its factory state, its consoles and
resets, how the Cortex-M7 image gets on it and off again, and what has been
verified. What this project builds for it is on
[the board page](../../boards/frdm-imx95-m7.md).

## Rules

- **Nothing on this board is programmed, fused, closed or written without the
  owner, an ordinary firmware flash included.** These boards become the HA HSM
  cluster. Only read-only work is open on it.
- No fuse, OTP, ELE lifecycle or SRK command, and no secure-boot command. No
  signed or AHAB-authenticated container.
- A read-only pass uses no `fuse prog`, `fuse override` or `fuse sense`, no
  `ahab_*` or `ele_message`, no `setenv` or `saveenv`, no `mmc` write, erase or
  partconf, and no `ums`, `uuu` or `fastboot`. SW4 stays on eMMC boot.
- **Never send a serial break.** It fires the Linux SysRq.
- Write no serial number, UID, ECID, MAC or eMMC CID into this tree. Keep the
  record files, the fuse dump among them, outside it.

## Factory state

| | |
|---|---|
| Board | NXP FRDM-IMX95-PRO, `fsl,frdm-imx95-pro`, board rev V3.3 (U-Boot `BOARD:`) |
| SoC | i.MX9596 Rev 2.0 (B0), part MIMX9596XVZXNAC, A55 at 1800 MHz, extended industrial (-40 to 125 C) |
| DRAM | 15.8 GiB LPDDR5 |
| ELE lifecycle | `0x0010`, OEM Open (U-Boot `ele_info` LC `0x40010`, SM `ele info`); equals the factory capture |
| SRK hashes | OEM SRKH and PQC SRKH all zero: not fused, secure boot not enabled |
| ELE firmware | 2.0.6, commit 09a9290a; SSSM state 4, TRNG state 0x3, CSAL state 0x2 |
| System Manager | Build 896, commit 44f76dcb (16 Jun 2026), config `mx95frdm-pro`, mSel 0, 3 logical machines |
| Boot ROM path | Boot device MMC1 (eMMC), normal mode, primary stage, image set 0 at offset 0x8000 |
| TF-A (BL31) | v2.14.1, `lf-6.18.20-2.0.0-rc2` |
| U-Boot | 2026.04-lf_v2026.04+g6eeef838dac+p0 (SPL and proper), environment not saved (default env, bad CRC) |
| OP-TEE | 4.10 (37c7fbf84c40eb9e), `/dev/tee0` |
| Linux | 6.18.20-2.0.0, NXP i.MX Distro 6.18-wrynose (`fsl-imx-xwayland`) |
| Consoles | J22 quad UART: interface 0 is the A55 (LPUART1, 115200 8N1), interface 2 the M33 SM monitor (`>$`, 115200), interface 4 the M7 (silent) |

The lifecycle read is U-Boot's `ele_info`, which only displays. This U-Boot has
no `ahab_status` command.

### Fuses (U-Boot `fuse read`, through the ELE)

| Banks | Read |
|---|---|
| 1 to 5, 16, 17, 41 to 51, 56 to 75 | all 8 words |
| 0, 6, 7, 22, 23, 39, 40 | some words |
| the rest of 8 to 39, 52 to 55, 76 to 95 | refused, ELE response `0xbc29` |

Read a refusing bank word by word. The ELE logs every refused read as an event
(`0x0397BC29`), so its event log holds those until a power cycle clears it.
Bank 6 words 0 to 3 are the UID and bank 1 words 4 to 7 the ECID: keep their
values out of this tree.

### eMMC

| | |
|---|---|
| Device | 29.64 GiB (31826378752 bytes, 62160896 sectors), HS400 enhanced strobe, 8-bit, 1.8 V |
| Table | DOS: p1 FAT32 (LBA), bootable, sectors 16384 to 540671 (256 MiB, `/run/media/boot-mmcblk0p1`); p2 Linux ext4, sectors 540672 to 25785229 (12 GiB, `/`). The rest is unpartitioned |
| boot0, boot1 | 33030144 bytes each, read-only (`force_ro` 1), both all zero: SHA-256 `5d1f03c3d35232b4f5042ffc8133935dbcae29f701e5a71eda33057644cab80d`, the hash of 33030144 zero bytes. The boot image is in the user area at 32 KiB |
| RPMB | 4 MiB |

A full eMMC backup has not been taken. The boot area has
([below](#1-back-up-the-boot-container)).

## SCMI to the System Manager (from the Linux boot log)

SCMI v2.1 over the mailbox transport, vendor `NXP:IMX`, firmware version
0x380; max message size 104 bytes, 20 messages, rx timeout 5000 ms.
NXP vendor protocols: 0x80 LMM v1.1 (3 logical machines), 0x81 BBM v1.0
(RTC, power key), 0x82 CPU v1.0 (9 CPUs: m33p, m7p, a55c0 to a55c5, a55p),
0x84 MISC v1.1 (7 device controls, 8 board controls). 13 performance
domains. The SM's `err` log held one SCMI error, channel 5, protocol 0x11
(power domain), message 0x2, status -4.

## Consoles

J22 is a four-port USB-UART bridge. Open each port at 115200 8N1, raw, with
`-hupcl`. Ports are named by role; ports 0 to 3 are USB interfaces 0, 2, 4 and 6.

| Bridge port | Role | Answer to a carriage return |
|---|---|---|
| 0 | A55 Linux console (`ttyLP0`) | a root shell prompt |
| 1 | System Manager (M33) debug monitor | `>$` |
| 2 | M7 console: the vendor's M7 image prints here (LPUART3) | nothing |
| 3 | silent | nothing |

If the A55 console is unreadable at 115200, read it at 57600: that is how the
board read before its first Linux `reboot`, and at 115200 after it.

## Reset behaviour

| Reset | What restarts |
|---|---|
| Linux `reboot` (port 0) | the A55 logical machine only. The SM, the ELE and the M7 keep running, the log starts at U-Boot SPL, and the ROM does not read the boot container again |
| SM monitor `reset` (port 1) | the whole system, from the boot container. The SM console shows the DDR OEI and the SM banner |

- **To start a new M7 image, use the SM's `reset`,** not a Linux `reboot`.
- `lm reset 1`, meant for the M7, rebooted the A55 and left the M7 running. The
  monitor's `lm` argument may not be the `lm info` row number. Confirm which
  logical machine it names in NXP's SM monitor documentation before the next
  `lm` command.
- The ROM and ELE boot banners need a power cycle and are not recorded.

## How the M7 is loaded

The SM starts the M7 in its own logical machine (LM1), from the M7 image in the
eMMC boot container, at vector 0 (the ITCM base). As configured (`mSel` 0) there
is no RAM-only route:

| Route | Why it is closed |
|---|---|
| Linux remoteproc | `lmm(1) not under Linux Control`: Linux only attaches. It cannot stop, load or start the M7 |
| A55 write to the TCM through `/dev/mem` | a read at `0x203C0000` ends in `Bus error`: the TRDC gives the A55 no access to the M7's TCM |
| SM monitor `md`, `mm` | reach no memory outside the monitor's own |
| SM monitor `cpu.w 1 vector` | `Invalid parameter(s)!`: the monitor sets no CPU vector |
| U-Boot `loady` and `bootaux` | not tried. U-Boot runs under the same TRDC as Linux, and `bootaux` on the i.MX 95 needs the M7 under AP control |

So our image needs one of: a boot container with our M7 image, which is an eMMC
write; an SM configuration with the M7 under AP control (`mSel` 1, also set in
the boot container); or a serial-download boot, which needs the boot-mode
switches and a USB cable. Each is an owner decision.

## Writing a boot container with our M7 image

The write touches the boot container's location only: no other partition, no
`saveenv`, no change to the root file system.

**Recovery, before any write.** Restore the backup from the A55 Linux
([Restore](#restore)). If the board does not boot, use uuu over USB serial
download, which needs the owner to set SW4.

### 1. Back up the boot container

p1 starts at sector 16384, so the image set lives in the eMMC user area between
32 KiB and 8 MiB. From the A55 Linux:

```
dd if=/dev/mmcblk0 of=emmc-head-8M.bin  bs=512 count=16384           # sectors 0..16383, MBR included
dd if=/dev/mmcblk0 of=imx-boot-orig.bin bs=512 skip=64 count=16320   # offset 0x8000 (32 KiB) to 8 MiB
```

The factory values:

| File | Device, offset | Size | SHA-256 (board and bench host alike) |
|---|---|---|---|
| imx-boot-orig.bin | eMMC user area (`mmcblk0`), 0x8000 | 8355840 | `1d775624af162149a6c974d8c838b8b618f027bcf70dad5dc9a1c397a890081f` |
| emmc-head-8M.bin | eMMC user area, 0x0 | 8388608 | `f2168cefa7eed2dd098bdf20f35d86a624bf4cf7e9e274aa4c48c529c920daa5` |

Copy both off the board and hash them again there. Keep one copy on the board and
one off it, and neither in git: they are NXP firmware.

The image set it holds (offsets from 0x8000):

| At | Container | Images |
|---|---|---|
| 0x0000 | ELE firmware, NXP-signed | ELE image at 0xC000, 0xE1D0 bytes |
| 0x8000 | boot container, version 2, unsigned (signature block without a signature), every image SHA-384 | 0: DDR training data marker; 1: OEI (M33, 0x1FFC0000); 2: System Manager (M33); 3: M7, 0x8C00 bytes at 0x303C0000 (ITCM base), entry 0; 4: U-Boot SPL (A55, 0x20480000); 5: dummy at 0x8B000000 |
| 0xEA800 | second container, unsigned | TF-A at 0x8A200000, U-Boot at 0x90200000, OP-TEE at 0x8C000000 |

### 2. Build

```
make BOARD=frdm-imx95-m7 IMX_BOOT=1 BUILD_DIR=build/imx95-imxboot firmware
```

That is the M7 image at the ITCM's base
([the board page](../../boards/frdm-imx95-m7.md)). The boot container around it
is trusted-imx95's ([imx95 R12](../../imx95/engineering.md)): this repository has
no tool that builds one. Only the M7 image may differ from the board's own
container. The ELE firmware, the OEI, the System Manager with its `mSel` 0
configuration, SPL, TF-A, U-Boot and OP-TEE stay the board's.

### 3. Write and read back

**Do not run this step without the owner.** Nothing on this board is
programmed, fused, closed or written without the owner, and only read-only work
is open on it ([Rules](#rules)).

Copy the container to the board, check its SHA-256 there, and check that the
device still reads as the backup just before the write. Then, from the A55
Linux:

```
dd if=imx-boot-m7.bin of=/dev/mmcblk0 bs=512 seek=64 conv=fsync,notrunc
sync
dd if=/dev/mmcblk0 bs=512 skip=64 count=16320 iflag=direct | sha256sum   # equals the file's
dd if=/dev/mmcblk0 bs=512 count=64 iflag=direct | sha256sum              # the first 32 KiB (MBR), unchanged
```

Then `reset` on the SM monitor, reading every port.

## Restore

**Do not run this step without the owner.** Nothing on this board is
programmed, fused, closed or written without the owner, and only read-only work
is open on it ([Rules](#rules)).

To return to the vendor image, from the A55 Linux:

```
dd if=imx-boot-orig.bin of=/dev/mmcblk0 bs=512 seek=64 conv=fsync,notrunc
```

Then SM `reset`. This restore has not been run. The bench board's container
still carries our earlier M7 image.

## Feature matrix

| Feature | Verified on the board | Record |
|---|---|---|
| Factory record: chip, lifecycle, fuses, eMMC layout, SCMI | Yes, read-only | #428 |
| Backup of the boot container | Yes. The same hash on the board and off it | #428 |
| Boot container with our M7 image, written and read back | Yes, with an earlier image linked at ITCM 0. The first 32 KiB did not change | #428 |
| The ROM, ELE and SM accept that container | Yes. The A55 reached the Linux login, and the SM shows the M7 in `RUN` at vector 0 | #428 |
| Our M7 image on its console | **Not verified.** Port 2 stayed silent: that image had no SCMI channel, so it could not ask the System Manager for the console's pads | #428 |
| Main's M7 image | **Not verified.** It has not run on the board | #474 |
| Restore of the vendor container | **Not verified** | #428 |

## What is not met yet

- **A boot of main's image.** It asks the System Manager for the console's pads
  over SCMI before the console starts
  (`src/hal/cortex-m/imx95/console_pins.c`), and its console is LPUART7
  (`TFW_IMX95_LPUART7_IRQ` in `src/hal/cortex-m/imx95/soc_regs.h`), not the
  LPUART3 the vendor's image uses. The next step builds it with `IMX_BOOT=1`,
  writes its boot container, resets through the SM and reads the M7 console.
- **A full eMMC backup** and the ROM and ELE boot banners.
- **AHAB.** The SRK hashes are not fused, and closing the part is an owner
  decision.
