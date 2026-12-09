# FRDM-MCXN947

> **Status: INFORMATIVE** · SPEC row: `mcxn947` (in progress) · Scope:
> `boards/frdm-mcxn947/`, `src/hal/cortex-m/mcxn94x/`, `boot/hal/cortex-m/mcxn94x/`
> · Last verified: 2026-11-16
>
> The board as data and the SoC half of the generic Cortex-M port
> ([`../cortex-m/README.md`](../cortex-m/README.md)). The application and
> tfw-boot build; no board has run either, and nothing writes the part over a
> debug probe. The normative contract is [`adding-a-board.md`](adding-a-board.md).

**NXP's manuals were not read**: nxp.com answered 404 to every request from
the lane, its home page included. Every value below comes from NXP's
MCUXpresso SDK, pinned by commit and SHA-256 in
[`../reference/README.md`](../reference/README.md), "Board sources". A value
that no pinned file states is written **not confirmed**.

## Requirements

The SPEC row (`docs/SPEC.md`, row `mcxn947`) and this page, audited against
main on 2026-11-16 (#459). Every test is a `RUN_TEST` in the file named;
"done" means built and host-tested, since no board has run an image.

| Requirement | Status | Code | Test |
|---|---|---|---|
| Board as data: id `0x46`, soft and enclave tiers, pin table | done | `boards/frdm-mcxn947/board.c`, `board_profile.h`, `profile.mk` | `test/unit/test_board_frdm-mcxn947.c`: `test_the_board_is_the_registered_mcxn947_id`, `test_the_pins_are_the_rgb_led_the_switches_and_the_tone_pin` |
| MCXN94x clock (FRO12M), pin banks, RAM ECC off | done | `src/hal/cortex-m/mcxn94x/hal_soc.c` | `test/unit/test_mcxn_soc.c`: `test_early_runs_the_core_from_fro12m`, `test_early_clocks_and_releases_the_five_pin_banks` |
| Watchdog (WWDT0) | done | `src/hal/cortex-m/mcxn94x/hal_soc.c` | `test/unit/test_mcxn_soc.c`: `test_arm_loads_tc_and_mod_then_feeds`, `test_pet_is_the_feed_alone` |
| Reset cause | done | `src/hal/cortex-m/mcxn94x/soc_reset.c` | `test/unit/test_mcxn94x_reset.c`: `test_each_source_with_a_value_maps_to_it` |
| LPUART4 link, interrupt-driven | done | `src/hal/cortex-m/mcxn94x/hal_uart.c` | `test/unit/test_mcxn94x_uart.c`: `test_init_baud_is_osr_sbr_for_115200`, `test_rx_reads_data_with_rdrf_set` |
| LPUART baud arithmetic | done | `src/hal/cortex-m/mcxn94x/lpuart_baud.c` | `test/unit/test_mcxn_lpuart.c`: `test_115200_from_fro12m_is_ratio_26_sbr_4` |
| GPIO | done | `src/hal/cortex-m/mcxn94x/hal_gpio.c` | `test/unit/test_mcxn94x_gpio.c`: `test_output_sets_only_its_pddr_bit`, `test_read_is_the_pins_pdir_bit` |
| PWM on the red LED (CTIMER0) | done | `src/hal/cortex-m/mcxn94x/ctimer_pwm.c`, `hal_pwm.c` | `test/unit/test_mcxn_ctimer_pwm.c`: `test_1khz_from_fro12m_is_pr_46_mr3_254`; `test/unit/test_mcxn_pwm_cmd.c`: `test_zero_returns_the_pin_to_gpio_and_a_write_takes_it_back` |
| Tone on P3_19 (CTIMER2) | done | `src/hal/cortex-m/mcxn94x/hal_tone.c`, `ctimer_tone.h` | `test/unit/test_mcxn94x_tone.c`: `test_first_start_clocks_then_programs_held_in_reset` |
| Analog read on LPADC0 | done | `src/hal/cortex-m/mcxn94x/hal_adc.c` | `test/unit/test_mcxn94x_adc.c`: `test_one_read_per_header_channel`, `test_only_the_vcc_reference_is_supported` |
| Pulse in and capture | done (generic port) | `src/hal/cortex-m/hal_pulse.c` | `test/unit/test_cm_pulse.c`: `test_pulse_in_high_100us` |
| I2C master on LPI2C2 (`I2C=1` row) | done | `src/hal/cortex-m/mcxn94x/hal_bus.c`, `lpi2c_timing.c` | `test/unit/test_mcxn_lpi2c.c`: `test_100k_from_fro12m`, `test_a_write_is_start_bytes_and_stop` |
| EEPROM over the user flash sector | done | `src/hal/cortex-m/mcxn94x/hal_eeprom.c` | `test/unit/test_mcxn94x_eeprom.c`: `test_a_second_write_keeps_the_rest_of_the_sector` |
| Application builds, in `firmware-matrix` and its own CI step | done | `boards/frdm-mcxn947/profile.mk`, `.github/workflows/ci.yml` step `make firmware BOARD=frdm-mcxn947` | build only: no host test runs the image (QEMU models no MCX part) |
| tfw-boot row `frdm-mcxn947:soft:soft:p256-soft:0:0` | done | `mk/boot.mk` `BOOT_SUPPORTED` | `bootloader-check` builds it; no test runs the image |
| tfw-boot polled LPUART4 | done | `boot/hal/cortex-m/mcxn94x/boot_uart.c`, `mcxn_uart.c` | `boot/hal/cortex-m/mcxn94x/test/test_mcxn_uart.c`: `test_start_sets_the_unit_up_as_a_polled_lpuart` |
| tfw-boot flash writer through the boot ROM driver | done | `boot/hal/cortex-m/mcxn94x/boot_flash.c`, `mcxn_flash.c` | `boot/hal/cortex-m/mcxn94x/test/test_mcxn_flash.c`: `test_a_platform_write_erases_and_programs_one_sector`, `test_the_rom_interface_is_pinned` |
| tfw-boot fit in the 32 KB region | done for both rows (measured, "tfw-boot" below) | `mk/boot.mk` `boot-size-check` | `make bootloader` size line, no unit test |
| DICE evidence, soft root | done (generic) | `boards/frdm-mcxn947/profile.mk` `BOARD_TIERS := soft` | `test/unit/test_dice_evidence.c`: `test_the_soft_root_evidence_frame_matches_the_literal` |
| DICE evidence on the EdgeLock secure subsystem (`CRYPTO=enclave`, CAPS tier 5, #426) | done, host-tested only: the DeviceID is made and signs inside ELS from the CDI slot tfw-boot leaves; whether that slot's properties allow HKDF is **not confirmed** until a board run (#426 slice 7) | `boards/frdm-mcxn947/profile.mk:36` `BOARD_TIERS := soft enclave`; `src/crypto/mcxn94x/provider_els.c:62` `tfw_crypto_init`, `:127` `tfw_crypto_sign`; `boot/hal/cortex-m/mcxn94x/boot_els.c:37` `tfw_boot_cdi_tier` | `test/unit/test_mcxn94x_provider_els.c`: `test_the_deviceid_derives_from_the_cdi_slot_not_the_device_key`, `test_sign_is_es256_and_verifies_under_the_exported_key`, `test_another_tier_handoff_derives_nothing`, `test_a_sign_error_deletes_the_slot_and_refuses_after`; `test/unit/test_dice_evidence.c:272` (built as `test_dice_evidence_enclave`): `test_the_enclave_evidence_frame_is_es256_under_the_deviceid`; `boot/hal/cortex-m/mcxn94x/test/test_mcxn_els_boot.c`: `test_the_handoff_names_the_enclave_tier`; `firmware-matrix` and the CI step `make firmware BOARD=frdm-mcxn947 CRYPTO=enclave` build the row |
| Enrollment through go-xkms into go-trusted-platform | not started on this board | the generic enrollment path only | none on this board: needs an image run on a board |
| Writing the part over the MCU-Link (pyOCD), record first | partial: recipes written, never run | `boards/frdm-mcxn947/profile.mk` `CM_FLASH_TOOL`, `mk/arch/cortex-m.mk` | none: needs the board |
| OTA_CONFIRM's request reaches flash | done, host-tested only: a read-modify-write of the platform sector through `tfw_mcxn_flash_update` (#626); a power loss mid-rewrite can lose the platform block ("EEPROM") | `src/hal/cortex-m/mcxn94x/hal_eeprom.c` | `test/unit/test_mcxn94x_eeprom.c`: `test_the_confirm_request_is_programmed_into_the_platform_sector` |
| Values the SDK does not settle ("Not confirmed" below) | partial | — | none: need the reference manual or UM12018 |

### Remaining slices

1. **OTA_CONFIRM through the ROM flash driver**: **done** (#626): the confirm
   request in `src/hal/cortex-m/mcxn94x/hal_eeprom.c` goes through
   `boot/hal/cortex-m/mcxn94x/mcxn_flash.c` (`tfw_mcxn_flash_update`) into the
   platform sector, proven by `test_the_confirm_request_is_programmed_into_the_platform_sector`
   in `test/unit/test_mcxn94x_eeprom.c`; a power loss mid-rewrite can still
   lose the platform block, as the requirement table says.
2. **EdgeLock DICE tier**: **done** (#1445) on the host: the ELS driver
   `src/hal/cortex-m/mcxn94x/els.c` and its boot side under
   `boot/hal/cortex-m/mcxn94x/`, proven by `test/unit/test_mcxn94x_els.c`
   against a model, and the `enclave` tier in `profile.mk` `BOARD_TIERS`
   (#426); its board run is slice 3's.
3. **First run on the board**: `make board-record`, `make boot-flash` and
   `make flash` on a FRDM-MCXN947 over the MCU-Link, the link answering on
   LPUART4; needs hardware: the board is at the bench, "Arrived", not yet
   worked on ([inventory](../development/bench/inventory.md)).
4. **Enrollment end to end**: the board's soft-tier evidence enrolled through
   go-xkms into go-trusted-platform; needs slice 3 and the other two projects.
5. **Close the "Not confirmed" items** below (pins, clock steps, WWDT
   prescaler, RAM ECC marker, ROM entry, erased-flash reads, I2C header, ADC
   reference, clock, alignment and pin mux), each by a citation on this page
   or a board measurement; needs the reference manual or UM12018, or hardware.
6. **SPEC row text**: `docs/SPEC.md` line 49 still says the tfw-boot fit "is
   not yet measured" while this page and `docs/cortex-m/README.md` give the
   measurement; the SPEC edit is the owner's.

## The board

| | | Source |
|---|---|---|
| Board id | `0x46`, allocated in [`board-id-registry.md`](board-id-registry.md) | |
| MCU | MCXN947, dual Cortex-M33; this port runs core 0 only | SDK device header `MCXN947_cm33_core0.h` |
| Flash | 2 MiB at `0x10000000` (Secure alias) | SDK `MCXN947_cm33_core0_flash.ld` |
| RAM | 312 KiB at `0x30000000` with RAM ECC off (`m_data`, `0x4E000`) | SDK flash linker script; `system_MCXN947_cm33_core0.c` |
| Core clock | FRO12M, 12 MHz, AHB divider 1 | SDK `clock_config.c`, `BOARD_BootClockFRO12M` |
| Debug UART | LPUART4 on LP_FLEXCOMM4, FRO12M, 115200 baud, interrupt 39 | SDK `board.h` (`BOARD_DEBUG_UART_*`); device header |
| Debug UART pins | P1_8 = FC4_P0, P1_9 = FC4_P1, both pin function 2 (`kPORT_MuxAlt2`) with the input buffer on; PORT1 clocked first. Which of P0/P1 is RX in LPUART mode is **not confirmed** | SDK `hello_world` `pin_mux.c` lines 46, 49, 68, 105-107, 113-114, 128-130, 136-137 |
| LEDs | red P0_10, green P0_27, blue P1_2 | SDK `board.h` (`BOARD_LED_*`) |
| Buttons | SW2 P0_23, SW3 P0_6 | SDK `board.h` (`BOARD_SW*`) |
| I2C bus | LPI2C2 on LP_FLEXCOMM2, FRO12M; P4_0 = SDA (FC2_P0), P4_1 = SCL (FC2_P1), pin function 2, open drain, pull-up, input buffer on; PORT4 clocked first. Which board header carries them is **not confirmed** | SDK `lpi2c/polling_b2b/master` `pin_mux.c` lines 136, 147-159, 170-182; device header |
| Analog pins | A2 P0_14 = ADC0_B14, A3 P0_22 = ADC0_A14, A4 P0_15 = ADC0_B15, A5 P0_23 = ADC0_A15 (SW2's pin); no source for A0 or A1, so neither is in the table | [`../reference/README.md`](../reference/README.md), the `frdm_mcxn947` rows |
| PWM | Pin 0, the red LED's P0_10, as CT0_MAT0 (pin function 4, `kPORT_MuxAlt4`): CTIMER0 in PWM mode, match 3 the period (reset on MR3, 255 counts), match 0 the duty as `255 - duty`, PR 46 from FRO12M (clock select 4, divide 1): 8-bit duty at 1001 Hz. The match output is low until the match, so duty 0 (MR0 255, past MR3) never matches and is low, duty 255 (MR0 0) is high all cycle. The LED is active low: a high duty is a dim LED. Configured on first write; a stop returns the pin to a GPIO output at 0 and stops the timer. **Built and host-tested on a register model, not run on the board** | SDK `simple_pwm` `pin_mux.c` lines 51, 82-83, 90-91; device header (`CTIMER_Type`, `CTIMER0_BASE`, `SYSCON` `CTIMERCLKSEL`, `CTIMERCLKDIV`, `CTIMERGLOBALSTARTEN`, `AHBCLKCTRL1`/`PRESETCTRL1` `TIMER0`); `fsl_clock.h` (`kFRO12M_to_CTIMER0`); `fsl_ctimer.c` (`CTIMER_Init`, `CTIMER_SetupPwmPeriod`) |
| Pulse | `PULSE_IN` and `PULSE_CAPTURE` on any digital pin of the board table: `src/hal/cortex-m/hal_pulse.c` polls the pin's level through `tfw_hal_gpio_read` (the bit in its GPIO bank's `PDIR`) and times the edges on SysTick, which counts the processor clock, `TFW_CM_CPU_HZ`, 12 MHz from FRO12M: the timer's resolution is 1/12 us, and the widths and timeouts are reported in whole microseconds. No pin is reserved for it and no peripheral is claimed. **Built, not yet run on the board** | `src/hal/cortex-m/hal_tick.c` (SysTick `CLKSOURCE`, the processor clock); `src/hal/cortex-m/mcxn94x/hal_soc.c` (FRO12M, `TFW_CM_CPU_HZ` 12 MHz); `src/hal/cortex-m/mcxn94x/hal_gpio.c` (`tfw_hal_gpio_read`) |

## Analog read

`ANALOG_READ` and `ADC_REF` run on LPADC0 (`src/hal/cortex-m/mcxn94x/hal_adc.c`):
**built and tested against a register model on the host
(`test/unit/test_mcxn94x_adc.c`), not run on the board.** The pin table's
`adc_ch` is the converter input, the channel number plus 32 for side B, so
`TFW_ADC_COUNT` is 64. Each read is one 12-bit single-ended conversion,
command 1 on software trigger 0, sample time 131.5 ADC clocks, popped from
FIFO 0 with a bounded wait and returned as the 12 raw bits. A read past the
wait answers `TFW_ERR_TIMEOUT`, unmaps the trigger and resets FIFO 0, and
every read after it answers `TFW_ERR_UNSUPPORTED` until init runs again, so
a conversion that finishes late is never taken for another channel's.
Side B is `CMDL.CTYPE` at 1 (device header lines 1380-1384). Init ungates and releases ADC0 in SYSCON0, clocks it from
FRO12M undivided, resets the converter and both FIFOs, powers it on, and
runs the offset and the gain calibration of both sides, each wait bounded;
a calibration that does not finish leaves every read `TFW_ERR_UNSUPPORTED`.
`ADC_REF` accepts VCC (reference option 1) and refuses the others. ADC1 is
not driven. The steps are fsl_lpadc's (`LPADC_Init`, the offset and the
auto calibration, one `CAL_REQ` waiting on both sides' `GCC`), each field's
place the device header's, both pinned in
[`../reference/README.md`](../reference/README.md); items 7 to 10 below are what the
pinned files do not settle.

**Verification.** Ran green in the lane container: `make host-test`, which
runs `test_mcxn94x_adc`; `make board-sweep`, which runs
`test_board_frdm-mcxn947` (host-test leaves the `test_board_*` suites to
board-sweep by design, `mk/host.mk`); `make lint`; `make lint-arch-leak`. Did
not run there: `make firmware-matrix` and with it `make ci`, because the lane
container has no arm-none-eabi-gcc (nor avr-gcc or qemu-system-arm). The ARM
build, link and size check of this board are left to CI.

## Tone

`TFW_FEATURE_TONE` is on: board pin 8, P3_19, the mikroBUS socket's PWM
pin, carries the tone.

| | | Source |
|---|---|---|
| Header pin | P3_19 is the mikroBUS socket's PWM pin (`MIKROBUS_PWM`, `&gpio3 19`). P3_2, the pin the SDK's `simple_match_interrupt` example takes CT4_MAT0 on, is on neither the mikroBUS nor the Arduino header map, so the tone does not use it | Zephyr `boards/nxp/frdm_mcxn947/frdm_mcxn947.dtsi` (zephyr `20141949`), `mikrobus_header` lines 75-92, line 86; `arduino_header` lines 94-119 |
| Pin | P3_19 as CT2_MAT1, CTIMER2 match 1, pin function 4 with the input buffer on; PORT3 clocked with the board's other banks (`hal_soc.c`). `TFW_TONE_PIN` 8, `TFW_MCXN_TONE_PIN_FN` 4 in `boards/frdm-mcxn947/board_profile.h` | NXP `MCXN947VDF-pinctrl.h` (hal_nxp `94438e50`, generated from the MCXN947VDF signal configuration): `CT2_MAT1_PIO3_19 N9X_MUX('3',19,4)` line 833, `N9X_MUX` lines 11-14 |
| Timer | CTIMER2 in timer mode, prescaler 0, FRO12M at divide 1; match 1 at half the period resets the counter (MCR MR1R) and toggles CT2_MAT1 (EMR EMC1), so no CPU is in the loop. CTIMER0 stays the PWM's. One tone at a time; a stop holds the counter in reset and returns the pin to a GPIO output at 0 | `src/hal/cortex-m/mcxn94x/hal_tone.c`, `ctimer_tone.h`; device header (`CTIMER_Type`, `CTIMER2_BASE`, `CTIMER_MCR_MR1R`, `CTIMER_EMR_EMC1`, `SYSCON_AHBCLKCTRL1_TIMER2`, `SYSCON_PRESETCTRL1_TIMER2_RST`, `SYSCON_CTIMERGLOBALSTARTEN_CTIMER2_CLK_EN`) |
| Status | **Host-tested, not run on a board**: `test_mcxn94x_tone` runs the register sequence against a register model | |

### Outstanding checks

1. **To confirm on the board**: a tone measured on the mikroBUS PWM pin, and
   in UM12018's schematic that nothing else on the board drives or loads
   P3_19 (Zephyr's `pinmux_sai1` also names it, as SAI1_RX_FS).

## What the port does not do

- Drive the EdgeLock secure subsystem, program a fuse, or start core 1.
- Disable the voltage and clock glitch detectors, which the SDK's
  `SystemInit` does.
- Write the part: pyOCD (`CM_FLASH_TOOL := pyocd`, target `mcxn947vdf`, from
  `pyocd pack install mcxn947vdf`) over the on-board MCU-Link. First
  `make board-record BOARD=frdm-mcxn947 CM_PROBE_SERIAL=<serial>` reads the
  whole flash at `0x10000000`; `make flash` and `make boot-flash` refuse until
  that record exists, and
  `make board-restore ... BOARD_RESTORE_IMAGE=build/records/<record>.flash.bin`
  writes it back and compares. No CMPA/CFPA read yet, and never a write there:
  their place in the map is not cited. Steps:
  [`../cortex-m/README.md`](../cortex-m/README.md).

## I2C bus

`make firmware BOARD=frdm-mcxn947 I2C=1` adds `-DTFW_CM_I2C=1`, which turns
`TFW_FEATURE_I2C` on and links `src/hal/cortex-m/mcxn94x/hal_bus.c`: a polled
LPI2C master on LP_FLEXCOMM2. The row is `soft:I2C=1` in `profile.mk`
`BOARD_ROWS`. SPI and 1-Wire return `TFW_ERR_UNSUPPORTED`.

**Built, not run.** The row builds and its sequence is tested against a
register model (`test/unit/test_mcxn_lpi2c.c`); no board has carried an I2C
element.

- Clock: the 12 MHz FRO through `FCCLKSEL2` and `FLEXCOMMCLKDIV2`, as the
  debug UART does. `lpi2c_timing.c` is the SDK's `LPI2C_MasterSetBaudRate`
  (FILTSCL 0) in 32-bit arithmetic: 100 kHz is prescale 0, CLKLO 61,
  CLKHI 55. A rate it cannot time within 5% is refused.
- Status: NACK on the address or a data byte is `TFW_ERR_NACK`; a bus another
  master holds is `TFW_ERR_TIMEOUT` without a START; arbitration lost is
  `TFW_ERR_BUSY`. Every transfer that reached the bus ends with a STOP, after
  the SDK's error recovery (flags cleared, FIFOs reset).

## tfw-boot

The boot row is `frdm-mcxn947:soft:soft:p256-soft:0:0` in `mk/boot.mk`
`BOOT_SUPPORTED`: the software DICE root, the soft store, P-256 signature
verify, the 32 KB boot region every Cortex-M row uses. The fit is
measured by `make bootloader` for that row (`mk/boot.mk`, `boot-size-check`):

```
tfw-boot frdm-mcxn947 flash   8492 / 32768    ram  8516 / 319488 (soft tier, p256-soft)
```

Flash is 8492 of the 32768-byte region, 24276 bytes (74%) of headroom; RAM is
8516 of 319488 bytes, 310972 bytes of headroom. Measured at commit `48d85486`
with arm-none-eabi-gcc 14.2.1 20241119 (Arm GNU Toolchain 14.2.Rel1).

The enclave row, `frdm-mcxn947:enclave:soft:p256-soft:0:0` (#426 slice 5),
keeps the CDI in the ELS: `boot/hal/cortex-m/mcxn94x/boot_els.c` links
in place of `boot/tier/cdi_soft.c`, along with the application's ELS driver
`src/hal/cortex-m/mcxn94x/els.c`. After a good verify it CKDFs the device key into
a layer 0 intermediate and HKDFs that into the CDI slot, with the measured
image hash as the data. It then deletes the intermediate: the SDK names no
slot lock, so a lock is not confirmed. The CDI is never exported to RAM; that
is Q2, the owner's open question. The slot numbers are named constants in
`boot_els.h`, all not confirmed (Q1). `test_mcxn_els_boot` covers it on the
register model.

```
tfw-boot frdm-mcxn947 flash   8308 / 32768    ram  8596 / 319488 (enclave tier, p256-soft)
```

Flash is 8308 of the 32768-byte region, 24460 bytes (75%) of headroom; RAM is
8596 of 319488 bytes, 310892 bytes of headroom, and `boot-size-check` passes.
Measured at commit `77c811ef` with arm-none-eabi-gcc 14.2.1 20241119 (Arm GNU
Toolchain 14.2.Rel1), cross-build only. At the same commit the soft row
measures `flash 8316 / 32768, ram 8596 / 319488`: the enclave row drops
`cdi_soft.c`'s UDS read and SHA-256 KDF and adds the ELS driver, and the two
come out 8 bytes apart.

**UART.** `boot/hal/cortex-m/mcxn94x/boot_uart.c` drives LPUART4 on the
application's pins at the same 12 MHz FRO, polled, no interrupt enabled. The
boot does not run `hal_soc.c`'s early setup, so it clocks PORT1 and
LP_FLEXCOMM4 itself. The rate is `src/hal/cortex-m/mcxn94x/lpuart_baud.c`'s,
shared with the application. A rate the clock cannot divide to leaves the UART
off. `mcxn_uart.c` holds the register sequence and its test runs against a
register model (`boot/hal/cortex-m/mcxn94x/test/test_mcxn_uart.c`).

**Flash.** `boot_flash.c` writes through the boot ROM's flash driver, with
interrupts masked for the call:

| | Value | Source (mcux-sdk `8a289764`) |
|---|---|---|
| ROM API tree | `0x1303FC00`; the flash driver is its fifth word | `drivers/mcx_romapi/flash/src/fsl_flash.c` lines 19, 128-132 |
| Driver table | version, then `flash_init`, `flash_erase`, `flash_program` | `fsl_flash.c` lines 47-48, 51-57; calls at 155, 178, 190 |
| Config | `flash_config_t`: block base, total size, block count, page and sector size, 5-word FFR and 5-word mode config, `nbootCtx`, `useAhbRead` | `drivers/mcx_romapi/flash/fsl_flash.h` lines 253-308 |
| Erase key | `kFLASH_ApiEraseKey` = `'l','f','e','k'` = `0x6B65666C` | `fsl_flash.h` lines 148, 160 |
| Success | `kStatus_FLASH_Success` = 0 | `fsl_flash.h` line 79 |
| Program unit | 512 bytes | `fsl_flash.h` line 198 |
| Sector, page, size | 8192, 128, 2097152 bytes | `devices/MCXN947/MCXN947_cm33_core0_features.h` lines 947, 949, 951 |

`mcxn_flash.c` reads each touched 8 KiB sector into one static buffer, merges
the new bytes, and erases and programs the whole sector, which is both
sector- and 512-byte-aligned. A sector already holding the bytes is left
alone. A span past the flash, an unaligned sector or a driver reporting
another sector size is refused. A nonzero ROM status comes back as
`TFW_ERR_INTERNAL`. The buffer is zeroed after every write. The driver's
config lives on the stack for the call; the buffer is the only static the
writer owns. Its test runs against a ROM model
(`boot/hal/cortex-m/mcxn94x/test/test_mcxn_flash.c`).

## EEPROM

The EEPROM command family is built (`TFW_FEATURE_EEPROM 1`,
`TFW_EEPROM_SIZE 1024`) and **not run on the board**.
`src/hal/cortex-m/mcxn94x/hal_eeprom.c`, which `hal_src` in `mk/firmware.mk`
picks over the generic `src/hal/cortex-m/hal_eeprom.c`, keeps the AVR's map:

| Address | Backing | Write |
|---|---|---|
| below `TFW_BOOT_EE_LEN` (`0x140`) | the platform window, `TFW_CM_PLATFORM_BASE` | refused (`TFW_ERR_RANGE`), but OTA_CONFIRM's request, a read-modify-write of the platform sector |
| `TFW_BOOT_EE_LEN` to 1023 | the user sector, `TFW_CM_USER_EE_BASE`, from its own zero | read-modify-write of the sector |

The user sector is the 8 KiB sector directly below the platform block's
(`board_profile.h` asserts it ends at `TFW_CM_PLATFORM_BASE` and starts past
the application slot). A write calls tfw-boot's flash helper,
`boot/hal/cortex-m/mcxn94x/mcxn_flash.c`, linked into the application, with
interrupts masked: it reads the sector into its buffer, merges, erases and
programs the whole sector through the ROM driver (the table above), and the
HAL then reads the bytes back. The helper is given the user sector's end as
the flash's end, so no user write erases the platform sector. A ROM failure
or a read-back mismatch is `TFW_ERR_INTERNAL` (the wire has no I/O status).
A power loss in the middle of a user write loses the user sector only, as a
power loss mid-write does on the AVR's EEPROM; the platform block is not
touched. The test runs against a flash model
(`test/unit/test_mcxn94x_eeprom.c`).

OTA_CONFIRM's request is the one write below `TFW_BOOT_EE_LEN`, and since
#626 it goes through the same helper, handed the platform sector's end: a
store into flash programs nothing, so the platform sector is read, merged,
erased and programmed whole, and read back. Its other bytes, tfw-boot's
provisioned block among them, are kept only in the helper's RAM buffer
across the erase (`tfw_mcxn_flash_update`), so a power loss between the
erase and the end of the program can lose the platform block as well as the
request. The next boot then finds no usable block:
`tfw_boot_platform_parse` (`boot/boot_platform.c`) returns
`TFW_ERR_NOT_PROVISIONED` for a lost magic or `TFW_ERR_CRC` for a torn one,
and `main` (`boot/boot_main.c`) goes to `tfw_boot_recovery`. With no pinned
key nothing verifies or boots until a programmer provisions the block again;
there is no second copy. Keep the supply up through OTA_CONFIRM on this
board.

## EdgeLock

Row #426 ([`../plans/426.md`](../plans/426.md)) runs the DICE layer-0 keys in
the MCXN947's EdgeLock Secure subsystem (ELS). This section is design only:
nothing here has run on the board, and nothing in this row writes a fuse, a
lock bit, CMPA/CFPA or the EdgeLock lifecycle. Every value is cited to a file
pinned in [`../reference/README.md`](../reference/README.md) at mcux-sdk
`8a289764`, by file and line; short names below:

| Short name | Pinned path |
|---|---|
| `dev.h` | `devices/MCXN947/MCXN947_cm33_core0.h` |
| `cfg.h` | `components/els_pkc/src/platforms/mcxn/inc/ip_css_design_configuration.h` |
| `Types.h`, `Ecc.h`, `Kdf.h`, `Hash.h`, `KeyManagement.h`, `Common.h` | `components/els_pkc/src/comps/mcuxClEls/inc/mcuxClEls_*.h` |
| `Internal.h` | `components/els_pkc/src/comps/mcuxClEls/inc/internal/mcuxClEls_Internal.h` |
| `Ecc.c`, `Kdf.c`, `KeyManagement.c`, `Hash.c` | `components/els_pkc/src/comps/mcuxClEls/src/mcuxClEls_*.c` |
| `mcux_els.c` | `components/els_pkc/src/platforms/mcxn/mcux_els.c` |
| `fsl_puf_v3.h` | `drivers/puf_v3/fsl_puf_v3.h` |

### Block and bring-up

The device header calls the block `S50_Type`: secure base `0x50054000`
(`dev.h` 64638), non-secure `0x40054000` (64640), `ELS` the pointer (64642).
The registers this row uses, offsets from the base, all fields of
`S50_Type` in declaration order (`dev.h` 61907-61937): `ELS_STATUS` 0x0 (61907),
`ELS_CTRL` 0x4, `ELS_CMDCFG0` 0x8, `ELS_KIDX0` 0x10, `ELS_KIDX1` 0x14,
`ELS_KPROPIN` 0x18, `ELS_DMA_SRC0` 0x20, `ELS_DMA_SRC0_LEN` 0x24,
`ELS_DMA_SRC1` 0x28 (61917), `ELS_DMA_RES0` 0x38, `ELS_DMA_RES0_LEN` 0x3C,
`ELS_ERR_STATUS` 0x4C (61926), `ELS_ERR_STATUS_CLR` 0x50, `ELS_KIDX2` 0x78
(61937), and the key-status registers `ELS_KS0`-`ELS_KS19`, 0x150-0x19C
(61939-61958).

Bring-up as the SDK does it on this part (`mcux_els.c`): set `GDET_REFCLK_EN`
and `TRNG_REFCLK_EN` in `SYSCON->REF_CLK_CTRL_SET` (37-38), open the
`kCLOCK_Css` gate (41), then the ELS enable command and a wait for it (44,
55; `Common.h` 450, 581).

Every command is started the same way (`Internal.h`): operands go to
`ELS_DMA_SRC0` and its length (63-64), `ELS_DMA_SRC1` (76), `ELS_DMA_RES0`
(102), key indexes to `ELS_KIDX0`/`1`/`2` (108, 115, 122) and the requested
key properties to `ELS_KPROPIN` (129); then `ELS_CMDCFG0` is written (140) and
`ELS_CTRL` with the command number in `ELS_CMD` (bits 7:3, `dev.h` 62071-62072)
plus `ELS_START`, `ELS_EN` and `BYTE_ORDER` (`Internal.h` 135-138, 141).

### Commands this row uses

| Plan step ([`426.md`](../plans/426.md) seam 2) | ELS command | Number (`cfg.h`) | Operands (`.c` lines) | Notes |
|---|---|---|---|---|
| `derive`: key derivation into a slot | CKDF (SP 800-108) or HKDF (RFC 5869) | 16 (153), 17 (154) | `Kdf.c` 47-51 (CKDF), 77-81 (HKDF): `KIDX0` = derivation key, `KIDX1` = target slot, `KPROPIN` = target properties, `SRC0` = derivation data | CKDF derivation data is 12 bytes (`Kdf.h` 64), HKDF 32 bytes (70); algorithm option `CKDF_ALGO` bits 12-13 (`cfg.h` 205-206), `HKDF_ALGO` bit 1 (208) |
| `derive`: P-256 key generation | KEYGEN | 8 (145) | `Ecc.c` 58-63: `KIDX0` = private-key slot, `KIDX1` = signing key, `KPROPIN`, `SRC0` = random data, `RES0` = public key | Deterministic: option bit 2 clear (`Ecc.h` 77-78, `cfg.h` 196); the private-key slot is also the source key material, which the output overwrites (`Ecc.h` 302-303); all ELS ECC is NIST P-256 (`Ecc.h` 18) |
| `p256_public`: public key export | none separate: KEYGEN writes the public key to `RES0` | — | `Ecc.c` 58-63 | 64 bytes (`Ecc.h` 151). KEYOUT (10, `cfg.h` 147) exports wrapped keys, not an ECC public key; `p256_public` keeps the KEYGEN output |
| `p256_sign`: sign a 32-byte digest | ECSIGN | 4 (141) | `Ecc.c` 165-168: `KIDX0` = key slot, `SRC0` = digest and length, `RES0` = signature | Hashed input: `ECC_VALUE_HASHED` 0 (`Ecc.h` 60), option bit `ECHASHCHL` 0 (`cfg.h` 187); signature 64 bytes (`Ecc.h` 152) |
| `clear`: delete a slot | KDELETE | 11 (148) | `KeyManagement.c` 65-66: `KIDX0` = slot, `CMDCFG0` = 0 | `KeyManagement.h` 184 |
| slice 4 hash (below) | HASH | 20 (157) | `Hash.c` 53-56: `SRC0` = input and length, `SRC1` = state, `RES0` = digest | SHA-256 is mode 0 (`Hash.h` 76), digest 32 bytes (126) |

### Key slots and properties

Twenty slots (`Types.h` 50). The properties a slot carries, as requested
through `ELS_KPROPIN` (`Types.h`) and read back in `ELS_KSn` (`dev.h`):

| Property | `Types.h` value (line) | `ELS_KSn` mask (`dev.h` line) |
|---|---|---|
| Size: 128, 256, 512 bits | 0, 1, 3 in bits 1:0 (57-60) | `KSIZE` 0x3 (62392) |
| Active | 1<<5 (62) | `KACT` 0x20 (62400) |
| Base slot | 1<<6 (63) | `KBASE` 0x40 (62404) |
| General purpose | 1<<7 (64) | `FGP` 0x80 (62408) |
| Retention | 1<<8 (65) | `FRTN` 0x100 (62412) |
| Hardware out | 1<<9 (66) | `FHWO` 0x200 (62416) |
| May derive by CKDF | 1<<16 (74) | `UCKDF` 0x10000 (62440) |
| May derive by HKDF | 1<<17 (75) | `UHKDF` 0x20000 (62444) |
| May sign (ECSIGN) | 1<<18 (76) | `UECSG` 0x40000 (62448) |
| Key-generation source | 1<<26 (84) | `UKGSRC` 0x4000000 (62480) |
| Device unique key | 1<<29 (87) | `UDUK` 0x20000000 (62492) |
| Privileged / not secure | 1<<30 (88), 1<<31 (91) | `UPPROT` 0xC0000000 (62496) |

The plan's slots: the derived slot is 256-bit, active, CKDF- or HKDF-derived
with the key-generation-source property; the P-256 private-key slot is
256-bit, active, sign-only. Which properties ELS refuses together is **not
confirmed**.

### Status and error bits

`ELS_STATUS` (`dev.h`): `ELS_BUSY` 0x1 (61973), `ELS_IRQ` 0x2 (61981),
`ELS_ERR` 0x4 (61989), `PRNG_RDY` 0x8 (61997), `ECDSA_VFY_STATUS` 0x30
(62005), `PPROT` 0xC0 (62015), `DRBG_ENT_LVL` 0x300 (62025), `DTRNG_BUSY`
0x400 (62035), `ELS_LOCKED` 0x10000 (62043).

`ELS_ERR_STATUS` (`dev.h`): `BUS_ERR` 0x1 (62212), `OPN_ERR` 0x2 (62220),
`ALG_ERR` 0x4 (62228), `ITG_ERR` 0x8 (62236), `FLT_ERR` 0x10 (62244),
`PRNG_ERR` 0x20 (62252), `ERR_LVL` 0xC0 (62260), `DTRNG_ERR` 0x100 (62264);
`ELS_ERR_STATUS_CLR` `ERR_CLR` 0x1 (62276). The SDK's wait, error read and
error reset are `Common.h` 581, 639 and 622. What each `ERR_LVL` value means,
and how long a command may take before a wait gives up, are **not confirmed**.

The `SYSCON` ELS registers (`ELS_ASSET_PROT`, `ELS_LOCK_CTRL`,
`ELS_OTP_LC_STATE`, `ELS_TEMPORAL_STATE`, `ELS_KDF_MASK`, `dev.h`
72365-72371) are lifecycle and lock controls: this row never writes them.

### The PUF and the derivation the plan uses

The PUF v3 driver can deliver a key to a register or over the key bus
(`kPUF_KeyDestRegister` 0x1, `kPUF_KeyDestKeyBus` 0x2, `fsl_puf_v3.h`
47-48), and ELS has a device-unique-key property (`Types.h` 87) and a
PUF key format for KEYIN (`cfg.h` 115). The plan's chain is: the device
unique key slot is the CKDF/HKDF derivation key; the derivation data is the
plan's label, reduced to the command's size (12 bytes for CKDF, or the
32-byte SHA-256 of the label for HKDF; this reduction is a design choice of
this row, not an SDK value); the derived key-generation-source slot feeds a
deterministic KEYGEN, which gives the P-256 key and its public key; ECSIGN
signs with it; KDELETE clears both slots.

**Not confirmed**: which slot holds the device unique key after reset, and
whether the ROM loads it from the PUF; whether the PUF needs an activation
code or enrollment first (the plan's Q4 bars a lane from enrolling it);
`ELS_CFG` and the `ELS_CMDCFG0` fields beyond the option bits cited above.
They are listed under the plan's Q1.

### Hash engine (slice 4)

Yes. The pinned configuration builds ELS with SHA-2 and the HASH command
(`ID_CFG_CSS_SHA2` 1, `cfg.h` 230; `HASH` 1, 255), and `Hash.h` gives
SHA-256 as mode 0 (76) with a 32-byte output (126) through
`mcuxClEls_Hash_Async` (237) and the SHA-direct path (265, 330). Slice 4's
sha256 can therefore go through the ELS HASH command, not
`src/crypto/sha256.c`; its throughput and the direct-mode bus rules are
**not confirmed**.

## Not confirmed

The SDK, pinned in [`../reference/README.md`](../reference/README.md), stands
in for the manuals. What it settles is cited; what it cannot is
still to be read in the *MCXNx4x Reference Manual* or UM12018 before a board
runs an image:

1. **Pins: settled in part.** Function 2 on P1_8 (FC4_P0) and P1_9 (FC4_P1)
   is `pin_mux.c`'s. That FC4_P0 is RX and FC4_P1 TX in LPUART mode is not in
   a pinned file: reference manual, LP_FLEXCOMM signal table.
2. **Clock steps: open.** `BOARD_BootClockFRO12M` sets the core LDO and DCDC to
   1.0 V, flash read wait states to 0 and SRAM to 1.0 V (`clock_config.c`
   lines 97-116). `hal_soc.c` leaves those steps out, relying on the reset
   values matching; no pinned file states the reset values: reference manual,
   SPC and FMU chapters.
3. **WWDT divide-by-4: open.** The SDK clocks WDT0 at the 1 MHz FRO divided
   by `WDT0CLKDIV` + 1 (`fsl_clock.c` lines 1719-1753). The WWDT's own fixed
   prescaler is not in a pinned file: reference manual, WWDT chapter.
4. **Reset marker under RAM ECC: open.** Silicon behaviour no SDK file states:
   reference manual, SYSCON RAM ECC.
5. **ROM entry at `0x10000000`: open.** The SDK links the image there
   (`MCXN947_cm33_core0_flash.ld`); that the ROM enters a plain image there with
   the SAU off is the ROM's behaviour: reference manual, boot ROM chapter.
6. **Platform block: settled in part.** The sector is 8 KiB
   (`MCXN947_cm33_core0_features.h` line 949), so the block at `0x101FE000`
   is the last sector, alone. That erased flash reads back over the AHB
   without an ECC fault is not in a pinned file, and tfw-boot's
   read-modify-write depends on it as much as the application does: reference
   manual, FMU chapter.
7. **User EEPROM sector: settled in part.** The sector size is the same
   line 949; that the ROM driver accepts an erase and a program of the sector
   below the platform block from the application, after tfw-boot has handed
   over, with the same `flash_init` call tfw-boot makes, is not in a pinned
   file: reference manual, flash chapter, and a run on the board.
8. **OTA_CONFIRM's request: done (#620).** It is programmed into the
   platform sector through tfw-boot's ROM flash helper
   (`tfw_mcxn_flash_update`), a read-modify-write that keeps the platform
   block's other bytes if it completes (a power loss mid-rewrite can lose
   them: "EEPROM" above), where `tfw_boot_nvm_read` finds it; a plain store
   into flash programmed nothing. Host-tested against the ROM flash model
   (`test_mcxn94x_eeprom`), not yet on the board.
9. **I2C header: open.** P4_0/P4_1 as SDA/SCL with function 2 is the SDK
   example's `pin_mux.c`. Which header pins they reach, and whether the board
   fits pull-ups, is not in a pinned file: UM12018, board schematic.
8. **Default reference pin: open.** `CFG.REFSEL` stays 0, the SDK's default
   ("option 1"), taken as the board's 3.3 V VREFH; which pin option 1 is, and
   what UM12018 ties it to, is not in a pinned file: reference manual, ADC
   chapter, and UM12018.
9. **ADC clock: open.** FRO12M (`ADC0CLKSEL` 3, `kFRO12M_to_ADC0`), divider 1,
   is the board's core clock and the reversible choice; that 12 MHz is inside
   the converter's range at the sample time used is not in a pinned file:
   data sheet, ADC characteristics.
10. **Result alignment: open.** The 12-bit result is taken from bits 14:3 of
    `RESFIFO`'s 16-bit `D`, as the SDK's lpadc examples shift it; that a
    standard-resolution single-ended result sits there is not in a pinned
    file: reference manual, ADC chapter.
11. **Analog pin mux: open.** Each read first releases the channel's board
    pins from the GPIO: the `PDDR` bit cleared and the `PCR` written 0 (pin
    function 0, no pull, input buffer off; `test_mcxn94x_adc` checks it lands
    before the trigger). SW2's pin is A5, so a read of A5 leaves the switch
    unread until its mode command sets it up again. That pin function 0 is
    the analog connection is taken, not confirmed. The analog function and input-buffer
    setting for an LPADC input are not in a pinned file: reference manual,
    PORT chapter, and the SDK's `lpadc` example `pin_mux.c`.
