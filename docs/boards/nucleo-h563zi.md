# NUCLEO-H563ZI

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> SPEC rows `stm32h5` and `cortex-m`; `boards/nucleo-h563zi/` and
> `src/hal/cortex-m/stm32h5/soc_console.h`, built and host-tested, not run on
> the board. SPEC row `stm32h5`'s second target (#14), beside the
> [STM32H573I-DK](stm32h573i-dk.md): ST's NUCLEO-H563ZI as data on the same
> `stm32h5` SoC. The board is built in CI and its tables are checked on the
> host; nothing has been flashed or measured on it. The normative contract
> is [`adding-a-board.md`](adding-a-board.md).

**Sources.** ST's user manual for the board, UM3115, and ST's CMSIS header
for the part, `stm32h563xx.h`, have not been read. Every value below that
only they state is **TO CONFIRM**, in this table and in the code comments
that carry it.

## The board

| Item | Value | Status |
|---|---|---|
| Board | NUCLEO-H563ZI, MB1404, Nucleo-144 | |
| Part | STM32H563ZIT6, Cortex-M33, no crypto accelerators | |
| Flash | 2 MiB, two 1 MiB banks of 8 KiB sectors at `0x08000000` | as the STM32H573IIK3Q's |
| SRAM | 640 KiB; the port uses SRAM1, 256 KiB at `0x20000000` | as the STM32H573IIK3Q's |
| Debug and console | on-board ST-LINK/V3E, its Virtual COM port on USART3 | TO CONFIRM (UM3115) |
| USART3 pins | PD8 TX, PD9 RX, alternate function 7 | TO CONFIRM (UM3115) |
| USART3 base | `0x40004800`, APB1PERIPH_BASE_NS + `0x4800` | TO CONFIRM (`stm32h563xx.h`) |
| USART3 clock enable | RCC_APB1LENR, RCC + `0x9C`, USART3EN bit 18 | TO CONFIRM (`stm32h563xx.h`) |
| USART3 interrupt | USART3_IRQn 60 | TO CONFIRM (`stm32h563xx.h`) |
| USART3 kernel clock | PCLK1 at reset (USART3SEL 0), 64 MHz from the HSI | TO CONFIRM (RM0481) |
| GPIOD | bank index 3, RCC_AHB2ENR bit 3 | TO CONFIRM (`stm32h563xx.h`) |
| LD1 green | PB0 | TO CONFIRM (UM3115) |
| LD2 yellow | PF4 | TO CONFIRM (UM3115) |
| LD3 red | PG4 | TO CONFIRM (UM3115) |
| User button B1 | PC13 | TO CONFIRM (UM3115); not in the pin table |

## The port

- **Board id `0x47`**, in the Cortex-M range
  ([`board-id-registry.md`](board-id-registry.md)), `BoardNUCLEOH563ZI` in
  the Go SDK.
- **The SoC is unchanged.** The part is the STM32H573IIK3Q's family, so the
  clock (the undivided 64 MHz HSI), the flash wait states, the watchdog and
  the GPIO driver are `src/hal/cortex-m/stm32h5/`'s. The memory map and the
  budgets in `profile.mk` are the STM32H573I-DK's.
- **The console is board data.** `soc_console.h` names the console USART,
  its clock enable, its interrupt and its pins as `TFW_H5_CON_*`; the
  board's `board_profile.h` sets `TFW_H5_CONSOLE_USART3`, and every other
  stm32h5 board keeps the STM32H573I-DK's USART1 on PA9/PA10, whose
  preprocessed `hal_uart.c` is unchanged. Both USARTs' kernel clocks run at
  64 MHz at reset, so the divisor arithmetic is shared.
- **The pins** are the three user LEDs on ports GPIOB, GPIOF and GPIOG; a
  Nucleo-144's LEDs light at a high pin.
- **Soft tier only.** The part has no crypto accelerators and the board no
  secure element, so `BOARD_TIERS` is `soft`.
- **The rows `make hw-test` runs** are chosen from
  `boardImages["nucleo-h563zi"]` (`sdk/go/cmd/tfwctl/e2e_rows_test.go`): the
  pins, the scheduler and attest, and the refusal row of each feature the
  image leaves out. `TestTheNucleoRunsItsRowList` holds the list. The board is
  reset through its ST-LINK, so `hw-test` needs `CM_PROBE_SERIAL`, and it has
  the STM32H573I-DK's bounds for its first byte and for attest, not measured
  here.
- **TrustZone-M split, built only (TZ=1, #590).** `profile.mk` sets
  `TZ_MAP` to `src/hal/cortex-m/tz/tz_map_nucleo_h563zi.h`, which sets the
  split:

  | Region | Base | Size |
  |---|---|---|
  | Secure code | `0x0C000000` | `0x1F800` |
  | Non-secure callable | `0x0C01F800` | `0x800` |
  | Non-secure code | `0x08020000` | `0x40000` |
  | Secure RAM | `0x30000000` | `0x10000` |
  | Non-secure RAM | `0x20010000` | `0x10000` |
  | Non-secure peripherals | `0x40000000` | `0x10000000` |

  The SAU table (`src/hal/cortex-m/tz/tz_regions.c`) holds four of them:
  the non-secure code, RAM and peripherals and the non-secure callable
  region. What it does not cover is Secure.

  `make tz-firmware BOARD=nucleo-h563zi` (`mk/arch/cortex-m-targets.mk`)
  builds the secure image, its veneer import library and the non-secure
  image, and size-checks them. CI runs it in
  `make integration-test-cortex-m`, which then runs the same split on QEMU's
  `mps2-an505`. The host test
  `test_tz_regions_nucleo_h563zi` (`test/unit/test_tz_regions.c`) checks the
  board's SAU table. Running the images needs TZEN=1 and the bank 1 secure
  watermark over the secure image's 128 KiB: option bytes the owner sets.
  Nothing in this tree writes an option byte.

## tfw-boot

One tfw-boot row, `nucleo-h563zi:soft:soft:p256-soft:0:0` of `BOOT_SUPPORTED`
in `mk/boot.mk`, which `make bootloader-check` builds, in the 32 KiB region at
the base of flash. The boot HAL is the STM32H573I-DK's
(`boot/hal/cortex-m/stm32h5/`). Its UART, `boot_uart.c`, takes the console from
`soc_console.h` as the application's does, so tfw-boot talks on USART3, PD8 and
PD9; `test_the_boot_uart_is_the_boards_console`
(`boot/hal/cortex-m/stm32h5/test/test_boot_h5_uart.c`) holds the register
writes on both boards. Its size is not recorded here: `make bootloader-check`
prints it, and fails if it leaves the region.

The plain images do not start: that tfw-boot has no pinned key and finds no
platform block. The set that starts is signed:

```sh
make board-record      BOARD=nucleo-h563zi CM_PROBE_SERIAL=<serial>
make cortex-m-dk-image BOARD=nucleo-h563zi
make bench-flash       BOARD=nucleo-h563zi CM_PROBE_SERIAL=<serial>
```

`make bench-flash` refuses until the record exists. It writes three parts, each
read back on its own:

| Part | Address |
|---|---|
| tfw-boot | `0x08000000` |
| the signed application | `0x08008000` |
| the platform block | `0x080FE000` |

It refuses a set that reaches the last sector of bank 2, `0x081FE000`, which
`board_profile.h` keeps for a user EEPROM (`TFW_CM_USER_EE_BASE`). No driver
writes that sector: the image has no EEPROM. The steps are in
[`../cortex-m/engineering.md`](../cortex-m/engineering.md#writing-a-silicon-board-record-first).

## What is not verified

- Every value marked TO CONFIRM above.
- Nothing has run on the board: no image has been flashed, and the console,
  the LEDs and the watchdog have not been seen to work.
- tfw-boot and the signed set: never flashed.
- The TZ=1 images: built and size-checked, never flashed; they need option
  bytes this tree does not write.
