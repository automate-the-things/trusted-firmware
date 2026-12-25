# Bench inventory

> **Status: REFERENCE** · Last verified: 2026-12-24

What you must own to run a board's hardware tests: the board, its probe or
adapter, and the parts some rows need. How to work a board, and what has been
verified on it, is on that board's page.

**Update this page when a board, a probe or a part a test needs changes.**

The bench boards need no special approval for development or test use. Fuses,
lock bits and eFuses stay under the rules on each board's page.

**Exception: the NXP FRDM-IMX95.** Nothing on it is programmed, fused, closed
or written without the owner, an ordinary firmware flash included: these
boards become the HA HSM cluster
([frdm-imx95.md](frdm-imx95.md)). Only read-only work is open on it.

## Boards

USB IDs tell you which adapter is which. Check the ID before you write to a
port.

| Board | Probe or adapter | Also needed for its hardware tests |
|---|---|---|
| Arduino Mega 2560 ([bench](mega2560.md), [board](../../boards/atmega2560.md)) | On-board USB serial (`2341:0042`) with the stock bootloader | An ISP programmer for the fuses, the EEPROM and tfw-boot. A W5100 Ethernet shield for the Ethernet rows, an ATECC608C (MIKROE-6774) for the element tier, and an SPI NOR part on D8 for the OTA store |
| Arduino Nano, ATmega328P ([bench](nano.md)) | On-board CH340 USB serial (`1a86:7523`) | An ISP programmer: no bootloader answered on the bench Nano. An ATECC608C (MIKROE-6774) for its tfw-boot row |
| ESP32-P4 PoE ([bench](esp32-p4.md), [board](../../boards/esp32p4-poe.md)) | On-board CH343 USB serial (`1a86:55d3`), for flashing, reset and the console | An Ethernet link to the board: the wire is TCP. One jumper for the [SPI loopback row](../../boards/esp32p4-poe.md#spi-loopback) |
| ESP32-C6, standalone | Not recorded | Not recorded: no run. The C6 on the ESP32-P4 board is held in reset and does not count |
| ST STM32H573I-DK ([bench](stm32h573i-dk.md), [board](../../boards/stm32h573i-dk.md)) | On-board STLINK-V3 (`0483:374e`), with the console on its Virtual COM port | pyOCD |
| ST NUCLEO-H563ZI ([board](../../boards/nucleo-h563zi.md)) | On-board STLINK-V3 | Not recorded: not run on the board |
| NXP FRDM-MCXN947 ([board](../../boards/frdm-mcxn947.md)) | On-board MCU-Link | pyOCD. Not run on the board |
| NXP FRDM-IMX95-PRO ([bench](frdm-imx95.md), [board](../../boards/frdm-imx95-m7.md)) | J22, a four-port USB-UART bridge | The owner's approval for any write. The hardware tests have not run |
| Raspberry Pi Pico 2 W, RP2350 ([board](../../boards/rp2350-pico2w.md)) | USB in BOOTSEL (`2e8a:000f`), with `picotool` | The board has no debug probe and its application does not drive USB: an SWD probe for debugging. Not run on the board |
| Nordic nRF54L15-DK ([board](../../boards/nrf54l15-dk.md)) | On-board J-Link, with the console on its virtual serial ports | Not recorded: not run on the board |

## Secure elements

An element is not a target: each needs a host board.

| Element | Host board | State |
|---|---|---|
| ATECC608C on a MIKROE-6774 Click board | Arduino Mega 2560 or Nano, on the I²C bus | Not verified: it has not answered on the Mega ([mega2560.md](mega2560.md#feature-matrix)) |
| Infineon OPTIGA Trust M V3 shield | Not recorded | Not run ([SPEC](../../SPEC.md) row `optiga-trust-m`) |
| NXP EdgeLock SE052F, Arduino-compatible board ([se052f.md](se052f.md)) | Not recorded | Not probed, written or fused |

## Programmers

You need one of these only where the table above asks for it.

| Part | What it is for | Limit |
|---|---|---|
| USBasp (`16c0:05dc`) | ISP for the AVR boards ([the USBasp path](../isp-route.md#the-usbasp-path)) | It cannot address the Mega's low 128 KB ([why](mega2560.md#the-usbasp-cannot-see-the-low-128-kb)). The Nano's 32 KB is within its reach |
| Atmel-ICE | ISP and debugging for the AVR boards; it reaches the whole ATmega2560 flash | Not verified on the Mega (#347, [when ISP does not answer](mega2560.md#when-isp-does-not-answer)) |
| SEGGER J-Link Ultra+ (`1366:0101`) | SWD and JTAG for the FRDM-IMX95 Cortex-M cores, the nRF54L15, the ESP32-P4 (RISC-V) and the Pico 2 W, with probe-rs or OpenOCD | No run on these boards is recorded |
