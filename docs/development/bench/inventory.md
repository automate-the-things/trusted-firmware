# Bench inventory

> **Status: REFERENCE** · Last verified: 2026-12-23

**Every slice that changes the bench updates this page.** It is the list of
bench hardware: each board and secure element at the bench and what has been
done with it, the programmers and debug probes, what is ordered and what is
still to buy. Each cell cites the page, section or
commit that says so. A part goes in **To buy** only when a page names it as
missing.

The bench boards need no special approval for development or test use. Fuses, lock bits and eFuses stay under the rules on each board's
page.

**Exception: the NXP FRDM-IMX95.** Nothing on it is programmed, fused, closed
or written without the owner, an ordinary firmware flash included: these
boards become the HA HSM cluster
([frdm-imx95.md](frdm-imx95.md)). Only read-only work is open on it.

## Boards

"Link when recorded" is each board and its link to the bench host as the
last record of it found them; it says nothing about the board's link today.
In that record the bench host's USB held an STLINK-V3 `0483:374e`, a WCH
Quad_Serial `1a86:55e8`, a WCH Single Serial `1a86:55d3` and the SEGGER J-Link
Ultra+ `1366:0101`. The Arduino Mega 2560 (`2341:0042`), the Arduino Nano
(CH340 `1a86:7523`) and the USBasp (`16c0:05dc`) were at the bench, not
attached: the host's USB ports are finite. No Pico 2 W (`2e8a:000f`), no
MCU-Link and no Atmel-ICE was on it.

| Board | Link when recorded | Probed | Flashed with our firmware | HIL passing |
|---|---|---|---|---|
| Arduino Mega 2560, the bench Mega (#7) | **At the bench, not attached** (no `2341:0042`) | Yes: signature `0x1E9801` through the stock bootloader, read only ([mega2560.md](mega2560.md#the-mega-on-main-e3a07e05), item 1); the Atmel-ICE ISP runs did not get past the signature read, and nothing was written ([mega2560.md](mega2560.md#the-atmel-ice-isp-run-347)) | Yes: `make flash BOARD=atmega2560 CRYPTO=soft`, main e3a07e05, the last write ([mega2560.md](mega2560.md#the-mega-on-main-e3a07e05), item 4) | **Passed, since regressed.** `make hw-test` 28 of 28 on main b0eab87 ([test-matrix.md](../../ethernet-transport/test-matrix.md#the-soft-ethernet-image-with-the-error-path-coverage-and-the-nor-check)). Later: 41 of 45 `TestFirmware*` rows on main a0f9902a ([mega2560.md](mega2560.md#the-mega-reflashed-with-main-a0f9902as-image), item 3); 33 of 55 on main e3a07e05 ([mega2560.md](mega2560.md#the-mega-on-main-e3a07e05), item 5) |
| Arduino Nano (ATmega328P, CH340) (#7, item 79) | **At the bench, not attached** (no CH340 `1a86:7523`, the Nano's adapter) ([nano.md](nano.md#the-bench-change)) | Partly: no bootloader answers, signature and fuses not read, they need ISP ([nano.md](nano.md#factory-values)) | No: nothing written ([nano.md](nano.md)) | Never run |
| ESP32-P4 PoE board, row `esp32-p4` (#48) | WCH Single Serial `1a86:55d3` (CH343), the P4's adapter ([nano.md](nano.md#the-bench-change)) | Yes: `chip-id` ESP32-P4 revision v3.2 ([esp32-p4.md](esp32-p4.md#the-reads)), again in row 48's flash run ([esp32-p4.md](esp32-p4.md#row-48-flash-layer-0-boot-check-wire-over-ethernet), step 1) | Yes, several times; last row 48's image, `App version` `…-ge41807f7`, `CRYPTO=none`, layer 0 verified, no eFuse moved; the board is left on it ([esp32-p4.md](esp32-p4.md#row-48-the-wire-over-ethernet-on-vlan-101)) | `make hw-test`: selected rows pass over TCP ([esp32p4-poe.md](../../boards/esp32p4-poe.md#feature-matrix)). HIL-0's `wirecheck` (PING, CAPS, SYS_INFO, ATTEST refused on the none tier) passed in run 3 ([esp32-p4.md](esp32-p4.md#runs)) and in row 48's VLAN 101 run ([esp32-p4.md](esp32-p4.md#row-48-the-wire-over-ethernet-on-vlan-101), step 4) |
| ESP32-C6, standalone | No record of its adapter; none of the IDs on the host is attributed to it | No record. The P4 board's on-board C6 is held in reset ([esp32-p4.md](esp32-p4.md#pins)) | No | Never run |
| ST STM32H573I-DK, row `stm32h5` (#126) | An STLINK-V3 `0483:374e` is on the host, the ID of the DK's on-board STLINK-V3E ([stm32h573i-dk.md](stm32h573i-dk.md#factory-state)) | Yes (#535), factory record taken first ([stm32h573i-dk.md](../../boards/stm32h573i-dk.md#bench-run)); the factory option bytes read with pyOCD ([stm32h573i-dk.md](stm32h573i-dk.md)) | Yes: main's image halts in tfw-boot without provisioning; the bench image (`make boot-flash BOOT_FLASH_HEX=<image>`) boots ([stm32h573i-dk.md](../../boards/stm32h573i-dk.md#bench-run)) | `make hw-test`: selected rows pass ([stm32h573i-dk.md](../../boards/stm32h573i-dk.md#feature-matrix-the-hw-test-rows)) |
| ST NUCLEO-H563ZI, row `stm32h5` | The STLINK-V3 `0483:374e` on the host has the DK's probe ID; no page records this board cabled | No ([nucleo-h563zi.md](../../boards/nucleo-h563zi.md): "built and host-tested, not run on the board") | No | Never run |
| NXP FRDM-MCXN947, row `mcxn947` | **Not connected**: no MCU-Link | No ([frdm-mcxn947.md](../../boards/frdm-mcxn947.md): "no board has run either") | No | Never run |
| NXP FRDM-IMX95, M7 core, row #428 | Probably the WCH Quad_Serial `1a86:55e8`: the board's J22 debug port is a CH9114 quad UART ([frdm-imx95.md](frdm-imx95.md), the Consoles row); no page records the ID against the board | Yes: the factory record, ELE lifecycle OEM Open, SRK hashes not fused ([frdm-imx95.md](frdm-imx95.md)) | Yes: the eMMC boot container carries our M7 image, which stays silent on the M7 console (no SCMI pin control in that image); the vendor container is backed up ([frdm-imx95.md](frdm-imx95.md#4-boot-and-the-m7-console), [board state](frdm-imx95.md#5-board-state-after-this-run)) | Never run |
| Raspberry Pi Pico 2 W (RP2350), row `rp2350` (#128) | Unconfirmed (not enumerated in BOOTSEL; application does not drive USB): no `2e8a:000f`, which is the BOOTSEL ID only; the write path holds the board in BOOTSEL and the port does not drive USB ([rp2350-pico2w.md](../../boards/rp2350-pico2w.md#the-port)), so a cabled Pico running its application would not show either. No record says whether it is cabled | No: the factory record is the first bench step ([rp2350-pico2w.md](../../boards/rp2350-pico2w.md)) | No | Never run ([rp2350-pico2w.md](../../boards/rp2350-pico2w.md): "has never run on the board") |
| Nordic nRF54L15-DK, row `nrf54l15` (#129, #17) | **Not connected**: the DK's on-board J-Link is not on the bench host's USB; the SEGGER J-Link Ultra+ is attached to the bench host | No ([nrf54l15-dk.md](../../boards/nrf54l15-dk.md): "nothing here has been measured on the board") | No | Never run |
| Infineon OPTIGA Trust M V3 shield, row `optiga-trust-m` (#127) | Not connected to a host board: no page records it wired | No ([SPEC](../../SPEC.md) row `optiga-trust-m`, status `in progress`) | Not applicable: an element, not a target | Never run |
| NXP EdgeLock SE052F board, row `secure-element-se05x` | At the bench, not attached to a host board ([se052f.md](se052f.md)) | No: "Nothing has been probed, written or fused" ([se052f.md](se052f.md)) | Not applicable: an element, not a target | Never run |
| MIKROE-6774 Click board (ATECC608C), the AVR element tier (#7) | Not connected: the Mega it sat on is not on USB | Yes, no answer: no ACK at `0x35` or `0x38` on the Mega's I²C bus ([mega2560.md](mega2560.md#first-write-eesave)) | Not applicable: an element, not a target | Never run: [SPEC](../../SPEC.md) row `ethernet-transport` runs it once the owner wires it |
| A second MIKROE-6774 Click board (ATECC608C), for the Nano's tfw-boot row ([nano.md](nano.md#whose-reset-the-usbasp-holds)) | At the bench, not attached | No | Not applicable: an element, not a target | Never run |

**Confirmed working:** `make hw-test` passed whole on the Arduino Mega 2560
([test-matrix.md](../../ethernet-transport/test-matrix.md#the-soft-ethernet-image-with-the-error-path-coverage-and-the-nor-check)),
since regressed ([mega2560.md](mega2560.md#the-mega-on-main-e3a07e05)).
Selected rows pass on the ESP32-P4
([esp32p4-poe.md](../../boards/esp32p4-poe.md#feature-matrix)) and on the
STM32H573I-DK
([stm32h573i-dk.md](../../boards/stm32h573i-dk.md#feature-matrix-the-hw-test-rows)).

**Not on the bench host's USB in the record** (no adapter): the Arduino Mega
2560, the Arduino Nano (CH340), the NXP FRDM-MCXN947 (MCU-Link), the Nordic
nRF54L15-DK (its J-Link), the two MIKROE-6774 ATECC608C boards, the OPTIGA
Trust M shield and the SE052F board (each on a host board) and the USBasp. One of the two
ST boards also needs its STLINK-V3 on USB if the one seen is the other's. The
Raspberry Pi Pico 2 W only if it is not cabled: its connection is unconfirmed
(not enumerated in BOOTSEL; application does not drive USB), see its row.

## Programmers

| Part | What it is for | Status source |
|---|---|---|
| USBasp clone | The ISP programmer for the AVR boards (#7) | At the bench, not attached. [isp-route.md](../isp-route.md#the-usbasp-path); it cannot address the Mega's low 128 KB ([mega2560.md](mega2560.md#the-usbasp-cannot-see-the-low-128-kb)) |
| Atmel-ICE | The AVR debugger and ISP programmer for the Mega 2560 (ICSP); it reaches the whole ATmega2560 flash | Broken; its replacement is in To buy. Used on the Mega under #347; no run got past the signature read ([mega2560.md](mega2560.md#the-atmel-ice-isp-run-347)) |
| SEGGER J-Link Ultra+ (commercial licence) | The ARM and RISC-V debug probe for the bench, SWD/JTAG: the FRDM-IMX95 Cortex-M cores, the nRF54L15, the ESP32-P4 (RISC-V) and the Pico 2 W | Attached to the bench host (`1366:0101`); probe-rs lists it as accessible. probe-rs and OpenOCD are installed, SEGGER software is not |

## Ordered

Nothing is on order.

## To buy

| Part | What it is for | Status source |
|---|---|---|
| SPI NOR part on the Mega's D8 | The external OTA store: `OTAAuthLetsTheCommandPastTheGate` in `make hw-test` (#7), and the staged OTA path on the bench (row `ota`) | [mega2560.md](mega2560.md#the-mega-on-main-d8d2297d): "still no SPI NOR part on D8", and the hw-test table: "A NOR part on D8 (`external store did not answer` at `ota-stage`)" |
| Atmel-ICE replacement | The AVR debugger and ISP programmer that reaches the whole ATmega2560 flash (Programmers) | The Atmel-ICE at the bench is broken (Programmers) |

## Other projects' hardware on the bench host

| Part | Status |
|---|---|
| A personal phone (`18d1:4ee7`) | On the bench host's USB only to test the xkey application for xkey-android; not a trusted-firmware target. App install and test over adb only; it is never wiped, flashed, unlocked, enrolled or otherwise modified. Flashing and enrollment tests wait for a second phone, not yet bought |
