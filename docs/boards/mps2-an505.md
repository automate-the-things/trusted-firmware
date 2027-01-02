# mps2-an505 (Arm AN505 under QEMU)

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> SPEC row `cortex-m`. A summary of what the board files in `boards/mps2-an505/` say, with each value cited to where the
> build reads it. The normative contract is [`adding-a-board.md`](adding-a-board.md);
> where this page and a board file disagree, the board file is right and this
> page is the defect.

Arm's MPS2+ FPGA image AN505, a Cortex-M33 (ARMv8-M, with TrustZone), as
`qemu-system-arm -M mps2-an505` models it. A test target, not a part. Its
ARMv7-M counterpart is [`mps2-an500`](mps2-an500.md). The decisions are
[`../cortex-m/architecture.md`](../cortex-m/architecture.md) and its ADRs.

## The machine

| | Value | Source |
|---|---|---|
| Core | `cortex-m33`, FPU off | `profile.mk` `CPU`; `mk/arch/cortex-m.mk` |
| SoC directory | `mps2`, shared with `mps2-an500`: `src/hal/cortex-m/mps2/`, `boot/hal/cortex-m/mps2/` | `profile.mk` `SOC` |
| QEMU machine | `mps2-an505` | `profile.mk` `QEMU_MACHINE` |
| Clock | 20 MHz | `profile.mk` `F_CPU`; `board_profile.h` `TFW_CM_CPU_HZ` |
| UART0 | `0x40200000`, external interrupts 32 and 33 | `board_profile.h` `TFW_MPS2_UART0_BASE`, `TFW_MPS2_UART0_IRQ_A`, `TFW_MPS2_UART0_IRQ_B` |
| LEDs | the FPGA I/O block at `0x40302000`, two user LEDs | `board_profile.h` `TFW_MPS2_FPGAIO_BASE`; `board.c` |
| Watchdog | `0x50081000`, its interrupt wired to the NMI | `board_profile.h` `TFW_MPS2_WDOG_BASE` |

Sources for the addresses and interrupts: Arm Application Note AN505 (Arm DAI
0505B), and QEMU `hw/arm/mps2-tz.c` and `hw/arm/armsse.c`.

## The memory map

The core runs Secure with the SAU off, so every memory address is the Secure alias.

| Address | Use | Source |
|---|---|---|
| `0x10000000` | tfw-boot, 32 KiB | `profile.mk` `BOOT_BASE`, `BOOT_SECTION` |
| `0x38000000` | the application slot, 128 KiB; at `0x38040000` in the A/B row (`BOOT_AB=1`) | `profile.mk` `APP_BASE`, `FLASH_BUDGET` |
| `0x38200000` | the image store, `0x42000` bytes, in the store and A/B rows | `profile.mk` `OTA_STORE`; `board_profile.h` `TFW_OTA_STORE_MEM_BASE`, `TFW_OTA_STORE_MEM_SIZE` |
| `0x383FF000` | the platform block, 4 KiB | `board_profile.h` `TFW_CM_PLATFORM_BASE`, `TFW_CM_PLATFORM_SIZE` |
| `0x30000000` | `.data`, `.bss` and the stack, 32 KiB, to `0x30007FFF` | `profile.mk` `RAM_BASE`, `RAM_END` |

The code region is RAM that QEMU loads from the raw images. A write "to flash"
is a store. In the A/B row QEMU loads the factory application at `0x38000000`
and the factory platform block at `0x383FE000`
(`TFW_CM_LOAD_APP_AT`, `TFW_CM_LOAD_PLATFORM_AT`). The regions inside the image
store are in [`../cortex-m/engineering.md`](../cortex-m/engineering.md#the-image-store),
and the slots in [its two-slot section](../cortex-m/engineering.md#two-slots).

## Board id

`0x40` (`board_profile.h` `TFW_BOARD_ID`), in the Cortex-M range of the
[board-id registry](board-id-registry.md), and `tfw.BoardMPS2AN505` in
`sdk/go/boardid.go`.

## Pins in summary

| | Value | Source |
|---|---|---|
| Pins | 3: the two user LEDs, outputs only, and pin 2, the shield 0 SPI select; 4 in the `ONEWIRE=1` row, pin 3 the 1-Wire line | `board_profile.h` `TFW_PIN_COUNT`; `board.c` |
| Ports | 2: the FPGA I/O block's LED and MISC registers; 3 in the `ONEWIRE=1` row, the third GPIO block 0 | `board_profile.h` `TFW_PORT_COUNT`; `board.c` |
| PWM | none by default; 2, the LEDs, in the `PWM=1` row | `board_profile.h` `TFW_PWM_COUNT` |
| ADC | none | `board_profile.h` |
| EEPROM | the 4 KiB platform window; tfw-boot's span `[0x000, 0x140)` is refused to `EEPROM_WRITE`, the user span is `[0x140, 0x1000)` | `board_profile.h` `TFW_EEPROM_SIZE`; `src/hal/cortex-m/hal_eeprom.c` |
| Tone | off by default; pin 1 in the `TONE=1` row | `board_profile.h` `TFW_TONE_PIN` |
| Pulse | off by default, on in the `PULSE=1` row | `profile.mk` `PULSE` |

## Buses

Each bus is off by default and on in its own row of `BOARD_ROWS`
(`profile.mk`). QEMU attaches no device to any of them.

| Bus | Block and base | Row |
|---|---|---|
| I2C | the shield 0 SBCon at `0x4020C000` (`TFW_MPS2_I2C_BASE`) | `soft:I2C=1` |
| SPI | the shield 0 PL022 at `0x4020A000` (`TFW_MPS2_SPI_BASE`); select pin 2, MISC bit 8 | `soft:SPI=1` |
| 1-Wire | bit-banged on GPIO block 0 at `0x40100000` (`TFW_MPS2_GPIO0_BASE`), bit 0, pin 3 | `soft:ONEWIRE=1` |

The rows `atecc608a:I2C=1` and `optiga:I2C=1` are size measurements: they are
built and size-checked, and no element answers on QEMU.

## Tone

`TONE=1` links `src/hal/cortex-m/mps2/hal_tone.c`: a square wave on pin 1,
flipped from the interrupt of TIMER0 at `0x50000000`, interrupt 3
(`TFW_MPS2_TIMER0_BASE`, `TFW_MPS2_TIMER0_IRQ`). A half period under 500
cycles, above 20 kHz, is refused with `TFW_ERR_RANGE`.

## PWM

`PWM=1` links `src/hal/cortex-m/mps2/hal_pwm.c`: a software PWM on the two
LEDs, 500 Hz in 256 steps, clocked by the dual timer at `0x40002000`,
interrupt 5 (`TFW_MPS2_DUALTIMER_BASE`, `TFW_MPS2_DUALTIMER_IRQ`). It works as
on `mps2-an500`: see [PWM there](mps2-an500.md#pwm).

## Boot

`BOOT_SUPPORTED` in `mk/boot.mk` carries four tfw-boot rows for the board, all
with the soft tier and P-256 verified in software. `make bootloader-check`
builds them.

| Row | What it adds |
|---|---|
| `mps2-an505:soft:soft:p256-soft:0:0` | the base row: measure and verify |
| `mps2-an505:soft:soft:p256-soft:1:0` | OTA in tfw-boot |
| `mps2-an505:soft:soft:p256-soft:0:1` | the image store |
| `mps2-an505:soft:soft:p256-soft:0:1:ab` | two slots, with a 60 s trial (`TFW_OTA_TRIAL_TIMEOUT_S`) |

The sizes are with the `mps2-an500` ones, in [Boot there](mps2-an500.md#boot).

Two builds replace tfw-boot. `TZ=1` builds the TrustZone-M split
(`make tz-firmware`): a secure image and a non-secure one. `TFM_NS=1`
links the application as TF-M's non-secure image (`make tfm-ns-image`), which
runs on QEMU's `mps2-an521`.

## What is tested, and how

`make integration-test-cortex-m-mps2-an505` builds the application and
tfw-boot, signs the application, and runs `test/integration/cortex-m/qemu_test.sh`:

- the signed image answers CAPS (board `0x40`, tier 1), takes a soft reset and
  answers again;
- a tampered image, and one signed with another key, stay silent;
- an image on a board with no key provisioned does not boot;
- the `hsm-*` cases drive the tamper-response engine. Only this board has them
  (`HSM := 1`).

`make integration-test-cortex-m-wire-mps2-an505` runs the tfwctl wire suite on
the board, then the store, two-slot, SPI, I2C, tone, pulse, 1-Wire and PWM
rows, and the row for version 3 of the claims set. The rows are listed in
[`../cortex-m/engineering.md`](../cortex-m/engineering.md#the-suite-rows-per-board).
The MPU rows run on `mps2-an500` only.

`make integration-test-cortex-m` and `make integration-test-cortex-m-wire` run
both MPS2 boards. CI runs the two in the Cortex-M job (`cortex-m`).

`make integration-test-cortex-m-tz` runs the `TZ=1` split: the non-secure image
calls into the secure one, and a non-secure read of secure memory faults.
`make integration-test-cortex-m` ends with it, so CI runs it.
`make integration-test-tfm-wire BOARD=mps2-an505` runs CAPS and
the attestation commands against the application under TF-M on `mps2-an521`, then
version 3 of the claims set, with the secure image as its layer `"s"`; CI runs it
through `scripts/tfm-qemu-wire-ci.sh`.

On the host, `make board-sweep` runs `test/unit/test_board_mps2-an505.c`.

## Limits

An emulated test target. It has no secure element, no converter and no Ethernet
here, and no device on its I2C and SPI buses. QEMU does not measure a pin, so
the tone and PWM rows check the answers, not the waveform. The platform block
and the image store are RAM: they survive a `system_reset`, not a new QEMU
process.
