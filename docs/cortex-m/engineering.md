# Cortex-M — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware, Cortex-M port (#161) · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

## Files

| File | Role |
|---|---|
| `mk/arch/cortex-m.mk` | The architecture: toolchain check, flags, RAM count, placement symbols, the flash refusal |
| `mk/arch/cortex-m-targets.mk` | `integration-test-cortex-m`, `integration-test-cortex-m-wire` and their QEMU runs; read on every invocation, so the tests need no `BOARD` |
| `mk/arch/cortex-m/image.ld` | The linker script for both images and both MPS2 boards (and every SoC without its own); every address comes in as a symbol |
| `src/hal/cortex-m/cm_regs.h` | The core registers the port uses (VTOR, AIRCR, SysTick, NVIC) and the `tfw_cm_*` barrier and interrupt-mask helpers |
| `src/hal/cortex-m/hal_early.c`, `hal_early.h` | The vector table, the C reset handler and the fault handler both images link; the reset marker |
| `src/hal/cortex-m/hal_reset_decode.h`, `hal_fault_frame.h` | The marker's decode to a reset cause; the fault record's layout |
| `src/hal/cortex-m/hal_sys.c`, `hal_tick.c`, `hal_nvm.c`, `hal_handoff.c`, `hal_eeprom.c` | The core half of `include/tfw/hal.h`; `hal_eeprom.c` is the EEPROM window over the platform block, linked in every image |
| `src/hal/cortex-m/hal_mpu.c` | The MPU guard regions, armed where the board sets `TFW_CM_MPU` |
| `src/hal/cortex-m/hal_types.h` | The architecture's HAL types |
| `src/hal/cortex-m/mps2/` | The SoC: `hal_uart.c`, `hal_gpio.c`, `hal_adc.c`, `hal_soc.c` (watchdog), `hal_tone.c`, `hal_pwm.c`, `hal_bus.c` over `sbcon.c` (I2C) and `pl022.c` (SPI), `soc_regs.h` |
| `boot/hal/cortex-m/boot_hal_cortex-m.c` | tfw-boot's core half of `boot/boot_hal.h` |
| `boot/hal/cortex-m/boot_ota_store_cortex-m.c` | The store rows' memory image store |
| `boot/hal/cortex-m/boot_factory.c`, `boot_factory_none.c` | The two-slot rows' factory copy; empty on one slot |
| `boot/hal/cortex-m/recovery_halt.c` | The refusal on a row without OTA in boot: halt, naming the reason in an EVENT frame (#542) |
| `boot/hal/cortex-m/mps2/boot_uart.c` | tfw-boot's polled UART |
| `boards/mps2-an505/`, `boards/mps2-an500/` | `profile.mk` (map, budgets, tiers, rows), `board_profile.h` (id, features, regions), `board.c` (pin table) |
| `test/integration/cortex-m/cm_image.c` | The signer and jig: provisions tfw-boot, signs the application three ways, writes the platform block and, per row, the staged images |
| `test/integration/cortex-m/qemu_test.sh` | The emulation test: one QEMU per case |
| `test/integration/cortex-m/qemu_wire_test.sh`, `qmp_pty.py`, `qmp_regs.py` | The wire suite's runs over a pty and QMP |
| `test/unit/test_board_mps2-an505.c`, `test_board_mps2-an500.c` | The pin tables on the host |
| `test/unit/test_mps2_bus.c`, `test_mps2_spi_row.c` | The bus driver over a simulated SBCon; the SPI=1 row's bus table |

## Requirements

Checked against SPEC row `cortex-m` (`docs/SPEC.md`) and this page's
invariants. Status is the code on main; a test is a file and the
test in it, or the make target that runs it. R1–R16 are the SPEC row's
text, R17–R24 this page's.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| R1 | A generic Cortex-M port, not tied to a board: a HAL and a boot-HAL port | done (QEMU) | `src/hal/cortex-m/hal_early.c`, `hal_sys.c`; `boot/hal/cortex-m/boot_hal_cortex-m.c` | `test/integration/cortex-m/qemu_test.sh` (`make integration-test-cortex-m`) |
| R2 | Cortex-M33 first: `mps2-an505`, board `0x40`, soft tier | done (QEMU) | `boards/mps2-an505/` | `test/unit/test_board_mps2-an505.c` `test_the_board_is_the_provisional_cortex_m_id` |
| R3 | Cortex-M7 first: `mps2-an500`, board `0x42`, sharing the MPS2 drivers and linker script | done (QEMU) | `boards/mps2-an500/`, `src/hal/cortex-m/mps2/`, `mk/arch/cortex-m/image.ld` | `test/unit/test_board_mps2-an500.c` `test_the_board_is_the_cortex_m7_qemu_id` |
| R4 | Boards are data, held in board profiles | done | `boards/<board>/profile.mk`, `board_profile.h`, `board.c` | `test/unit/test_board_mps2-an505.c` `test_a_pin_beyond_the_board_is_refused` (`make board-sweep`) |
| R5 | Per-architecture code only behind the HAL, the boot HAL and the board profiles | done: the leak gate holds, and cppcheck analyses the Cortex-M HAL and boot HAL once per Cortex-M board with that board's header | `mk/host.mk` `lint-arch-leak` (`ARCH_LEAK_CM_PAT`), `lint` (`LINT_ARCH_RUNS`) | `make lint-arch-leak-selftest`; `make lint` (prints `cppcheck cortex-m:<board>:<soc> clean` per run) |
| R6 | ADR for the reference part and CI emulation target (#14) | done: accepted | `docs/cortex-m/adr-reference-part-and-emulation.md` | none: a decision record |
| R7 | ADR for the trust model and TF-M (#15) | done: accepted; its questions 3 and 5 to 13 are open | `docs/cortex-m/adr-trust-model-vs-tf-m.md` | none: a decision record |
| R8 | The reference part is the i.MX 95 M7 (row `imx95`) | partial: board and SoC built and host-tested, not run on silicon | `boards/frdm-imx95-m7/`, `src/hal/cortex-m/imx95/` | `test/unit/test_board_frdm-imx95-m7.c` `test_the_board_is_the_next_provisional_cortex_m_id` |
| R9 | The second target is the STM32H5 (row `stm32h5`) | partial: board, SoC and boot flash driver built and host-tested; the STM32H573I-DK has run console, `CAPS` and tfw-boot's verify and boot (`docs/boards/stm32h573i-dk.md` "Bench run"); the TF-M secure world is built in CI and not run on the board; the NUCLEO-H563ZI has no bench run | `boards/stm32h573i-dk/`, `src/hal/cortex-m/stm32h5/`, `boot/hal/cortex-m/stm32h5/` | `test/unit/test_board_stm32h573i-dk.c` `test_the_board_is_its_registered_id`; `test/unit/boot/test_boot_stm32h5_flash.c` |
| R10 | Until hardware arrives, the targets are emulated in QEMU for CI; CI's Cortex-M job runs `make integration-test-cortex-m` | done | `mk/arch/cortex-m-targets.mk`; `.github/workflows/ci.yml` step "make integration-test-cortex-m (toolchain image)" | `test/integration/cortex-m/qemu_test.sh` |
| R11 | tfw-boot verifies a P-256 signature in software and boots the firmware, which answers `CAPS` across a reset; a tampered image and one signed with another key are refused | done | `boot/hal/cortex-m/boot_hal_cortex-m.c`, `boot/verify/p256_key_slot.c`; signer `test/integration/cortex-m/cm_image.c` | `test/integration/cortex-m/qemu_test.sh` |
| R12 | Both MPS2 boards build with two slots (`BOOT_AB=1`), swap-move, slots and platform block in memory QEMU's reset does not reload, a tfw-boot A/B row per board | done | `boot/hal/cortex-m/boot_slots.h`, `boot/hal/cortex-m/mps2/boot_flash.c`, `boards/mps2-an50*/profile.mk` | `test/unit/boot/test_boot_slots_mps2.c` `test_no_two_regions_overlap` |
| R13 | `make integration-test-cortex-m-wire` runs five A/B Go tests on both boards: OTA_INFO on both slots, a confirmed update kept, an unconfirmed one rolled back, an image below the floor refused, a trial ended by the watchdog and rolled back | done | `test/integration/cortex-m/qemu_wire_test.sh`; `.github/workflows/ci.yml` | `sdk/go/cmd/tfwctl/ota_ab_qemu_test.go` `TestQEMUABInfo`, `TestQEMUABConfirm`, `TestQEMUABRollback`, `TestQEMUABFloor`, `TestQEMUABWatchdog` |
| R14 | Each silicon board is written through one probe tool; `make board-record` first, `make flash`, `make boot-flash` and `make bench-flash` refuse without the record, `make board-restore` writes it back | done (tooling), except `frdm-imx95-m7`, which names no probe tool, so its write goals refuse | `mk/arch/cortex-m.mk` (`CM_TOOL_*`, `cm_read_*`, `cm_write_*`), `mk/board-restore.mk` | `scripts/test_cortex_m_flash.py` `test_write_without_record_is_refused`, `test_a_set_without_a_record_is_refused`, `test_restore_needs_a_record` (`make scripts-test`) |
| R15 | No option-byte, protection, lock, OTP or fuse operation is ever run | done | `mk/arch/cortex-m.mk` (`CM_PROBE_ARGS` refusal; `make lock-check` only reads) | `scripts/test_cortex_m_flash.py` `test_no_refused_operation_in_any_line`, `test_refused_probe_args`; `scripts/test_lock_check.py` `test_no_call_writes`, `test_probe_arguments_keep_their_refusal` |
| R16 | Then hardware, in the order SE052F, i.MX 95 M7, STM32H5 | partial: the STM32H573I-DK has run (R9); the i.MX 95 M7 has not (R8) | — | none yet: needs the boards |
| R17 | No `#if` outside the places [the reference-part ADR](adr-reference-part-and-emulation.md#context) lists | done | every Cortex-M file selected by `ARCH` and `SOC` in `mk/` | `make lint-conditionals` (`mk/host.mk`) |
| R18 | One reset path; the reset marker outlives one reset and decodes to `WATCHDOG`, `SOFTWARE` or `PANIC` | done | `src/hal/cortex-m/hal_early.c`, `hal_reset_decode.h` | `test/unit/test_cm_reset_cause.c` `test_the_markers_are_the_words_the_images_write`; `sdk/go/cmd/tfwctl/reset_qemu_test.go` `TestQEMUResetCause` |
| R19 | The fault record keeps PC, LR and xPSR across the panic reset | done | `src/hal/cortex-m/hal_fault_frame.h`, `hal_early.c` | `test/unit/test_cm_fault_frame.c` `test_the_record_keeps_pc_lr_and_xpsr`; `sdk/go/cmd/tfwctl/fault_qemu_test.go` `TestQEMUFaultPanic` |
| R20 | Two images, one address formula from `RAM_END`; `NOLOAD` sections neither reset handler touches | done | `mk/arch/cortex-m.mk`, `mk/arch/cortex-m/image.ld`, `src/hal/cortex-m/hal_handoff.c` | `test/integration/cortex-m/qemu_test.sh` (the handoff across both images); `test/unit/hal/test_cm_handoff.c` `test_block_is_the_whole_handoff_section` |
| R21 | tfw-boot enables no interrupt: its UART polls | done | `boot/hal/cortex-m/mps2/boot_uart.c` | `boot/hal/cortex-m/mps2/test/test_boot_mps2_uart.c` `test_init_enables_tx_and_rx_and_no_interrupt`, `test_off_waits_for_tx_then_clears_and_acks_both_interrupts`; `test/integration/cortex-m/qemu_test.sh` |
| R22 | The UART's first byte is written by `tfw_hal_uart_tx_try`; a full receive ring drops the byte | done | `src/hal/cortex-m/mps2/hal_uart.c` | `test/unit/test_mps2_uart.c` `test_tx_try_writes_the_first_byte_to_data`, `test_tx_try_refuses_when_the_ring_is_full` |
| R23 | No `delay()`: `tfw_hal_delay_us` counts SysTick across reloads | done | `src/hal/cortex-m/hal_tick.c`, `cm_cycles.h` | `test/unit/test_cm_pulse.c` `test_delay_us_spans_reloads` |
| R24 | The watchdog disarms before any global is touched and marks its reset | done | `src/hal/cortex-m/mps2/hal_soc.c` | `test/unit/test_mps2_soc.c` `test_early_disarms_a_running_watchdog_through_the_lock`, `test_arm_marks_the_reset_as_the_watchdog` |

"No allocator" (`tfw_hal_free_ram` from `__heap_start`) is pinned on the
host by `test/unit/hal/test_cortexm_sys.c`
`test_free_ram_is_the_stack_less_the_heap_start` and
`test_a_deeper_stack_leaves_less_free_ram`, as the AVR and ESP32
halves are by `test/unit/hal/test_avr_sys_mutate.c` and
`test/unit/test_esp_sys_mutate.c`.

## MPU guards on the M7

`src/hal/cortex-m/hal_mpu.c` arms three no-access, execute-never PMSAv7
regions from `tfw_cm_reset` (`hal_early.c`) on `mps2-an500` (`TFW_CM_MPU` in
its `board_profile.h`): a 32-byte null guard at 0, a 2 KiB stack guard at the
stack floor (`__heap_start`), and tfw-boot's region, hidden from the
application. tfw-boot disarms its own table in `tfw_boot_jump_application`
(`boot/hal/cortex-m/boot_jump.c`). A violation escalates to HardFault and
ends in `PANIC`. The guard holds because every Cortex-M build refuses a frame
over 1024 bytes, a VLA and `alloca` (`mk/arch/cortex-m.mk`
`CM_FRAME_CFLAGS`, on the LTO link too), so no frame steps over it;
`make cm-frame-bound-check`, run by `bootloader-check`, proves the refusal.
Tests: `test/unit/test_cm_mpu.c` (`make host-test`) on the region table, and
`TestQEMUMPUNullRead`, `TestQEMUMPUBootRead` and `TestQEMUMPUStackGuard`
(`sdk/go/cmd/tfwctl/mpu_qemu_test.go`), the `mpu`, `mpu-boot` and
`mpu-stack` cycles of `make integration-test-cortex-m-wire` on `mps2-an500`.
They are three more boots of `boot.bin` ([the wire suite](#the-wire-suite-on-qemu)):
`TestQEMUMPUNullRead` loads from address 0, `TestQEMUMPUBootRead` from
tfw-boot's region, and `TestQEMUMPUStackGuard` overflows into the stack guard.
Each reads `PANIC` after the reset and checks CFSR and MMFAR at the HardFault.

## The STM32H5's way to the application

On the STM32H5, `boot/hal/cortex-m/stm32h5/boot_hide.c` takes the place of
`boot_jump.c` (`BOOT_JUMP_SRCS` in `mk/boot.mk`). It raises the part's hide
level from 1 to 2 before the application's first instruction. What the level
protects is in
[fuses-and-lockbits.md](../security/fuses-and-lockbits.md#the-stm32h573s-lock-check).

tfw-boot cannot raise the level and then jump, because its own code is in the
flash that the level closes. `tfw_cm_boot_hide_start` does this instead:

1. It reads the level in `SBS_HDPLSR`. Anything but 1 is a refusal.
2. It turns the UART off and defines MPU region 0: the application's region,
   read-only and executable, not yet enabled. The MPU is on, with the default
   map for every other address.
3. It calls `JumpHDPLvl2`, ST's service in system flash for a part with
   TrustZone disabled (RM0481 Rev 6, 7.7.1). The service raises the level,
   enables the region, loads the stack pointer and enters the application's
   reset handler. It returns only when it refuses.

After a refusal no application starts. tfw-boot clears the handoff block, which
holds the CDI, and goes to recovery with `TFW_ERR_BAD_STATE`, as it does for an
image that does not verify. There is no way back to the plain jump.

The region stays enabled while the application runs, because `hal_mpu.c` arms a
table of the application's own only on `mps2-an500`. So a store to the
application's own region faults. No code of the application makes one: its
EEPROM sector is outside the region, and the STM32H5's tfw-boot rows have no
OTA.

Tests: `boot/hal/cortex-m/stm32h5/test/test_boot_h5_hide.c` (`make boot-test`),
over a register model, with a stand-in for ST's service. No part and no
emulator has run it; the board page lists
[what is not confirmed](../boards/stm32h573i-dk.md#tfw-boot).

## TF-M on the M33

ADR #15 option (b1) and follow-up F1 (#608). The secure
world is TF-M v2.3.1 Profile Medium with BL2 (MCUboot) and our DICE layer
as an Application RoT partition (`src/tz/tfm`, built by `make tfm-secure
BOARD=stm32h573i-dk`). `scripts/tfm-measure.sh` measures it on the
STM32H573I-DK: two secure trees, one plain and one with the partition and
TF-M's Initial Attestation service. The partition reads the hash of the
image BL2 booted from that service's token, and the build closes the service
to the non-secure side
([MCUboot's measurements under TF-M](../manifest-device-layers/engineering.md#mcuboots-measurements-under-tf-m)).
The secure image's growth is therefore the partition's, the service's and that
of the crypto configuration they need together; the partition's own share is
its input sections in `tfm_s.map` (`libtfm_app_rot_partition_tfw_dice.a`).
`make scripts-test` runs `scripts/test_tfm_measure.py` over a fixture map.

On the STM32H573I-DK BL2 is MCUboot: `mk/boot.mk` carries a soft tfw-boot row
for the board (`stm32h573i-dk:soft:soft:p256-soft:0:0`) and none for its
`stm32h5` tier. `TFM_NS=1` links the application into TF-M's non-secure region
(`make tfm-ns-image`): on mps2-an505 that of the an521 platform, on the
STM32H573I-DK that of TF-M's `stm/stm32h573i_dk` platform (built on the host,
not run on the board), and `make integration-test-tfm-wire` runs wire rows
against it on QEMU `mps2-an521` (the wire run, below).

| Partition | flash | RAM | Source |
|---|---|---|---|
| tf-m-extras' example partition (the stub, one IPC service) | 580 B | 576 B | `scripts/tfm-measure.sh` on the stub partition, ADR #15's F1 table (#483) |
| our DICE partition | 3624 B (3.5 KiB) | 4152 B (4.0 KiB) | the link map (`libtfm_app_rot_partition_tfw_dice.a` in `tfm_s.map`), from `scripts/tfm-measure.sh --dice-build` on `make tfm-secure`'s tree: TF-M TF-Mv2.3.1 (0b40d7806136), `stm/stm32h573i_dk`, `profile_medium`, BL2 on, Initial Attestation in the tree with the partition only, MinSizeRel, arm-none-eabi-gcc 14.2.1 20241119, CMake 3.31.6 |

The two figures for the partition differ in what they count. The link map
counts our archive only: 3624 B of flash and 4152 B of RAM. The secure image
is 108744 B of flash and 52392 B of RAM with the partition and 82076 B and
44936 B without it: 26668 B (26.0 KiB) of flash and 7456 B (7.2 KiB) of RAM
more. By the two link maps 16740 B of that flash is TF-M's crypto library,
which the tree with the partition builds with the extra crypto configuration
described below; TF-M's attestation service and the two libraries that encode
its token (`libtfm_t_cose_s.a`, `libqcbor.a`) are 5240 B. In the same run BL2
(MCUboot) is 49092 B (47.9 KiB) of flash and 26168 B (25.5 KiB) of RAM, and BL2 with the
secure image with the partition 157836 B (154.1 KiB) and 78560 B (76.7 KiB).

The stub has no crypto and no builders; ours links the DICE core, the
template walker, the UCCS encoder, the reader of the attestation token and the
PSA Crypto provider, and at 3.5 KiB of flash it comes in under the plan's
estimate (4 to 6 KB).
The `TZ=1` image (`src/hal/cortex-m/tz/`) is not this secure
world: it is the SAU and NSC fixture QEMU mps2-an505 runs
(`make integration-test-cortex-m-tz`), since TF-M has no platform for that
machine (ADR #15 open question 11). CI builds it for the NUCLEO-H563ZI and
runs it on mps2-an505, both in `make integration-test-cortex-m`. In the TF-M
build, BL2 is MCUboot; the
default build uses tfw-boot (`BOOT_SUPPORTED` in `mk/boot.mk`).
The secure world is built in CI and has not run on the board; its bench run
is the section "TF-M bench run" of `docs/boards/stm32h573i-dk.md`, and what is
left of it is in the onboarding ADR
(`docs/multi-arch/adr-stm32h573i-dk-onboarding.md`).
TZEN and the secure watermark may be set and regressed on the dev
board; nothing permanent (no OTP, fuse or lock).

Q4 (ADR #15 open question 11): TF-M's own `arm/mps2/an521`
platform is the upstream one QEMU models (`mps2-an521`, the
`qemu-system-arm` of the toolchain image), so the partition runs under
emulation with no platform code of ours. The tfm-secure job's
"DICE smoke on QEMU mps2-an521" step runs `scripts/tfm-qemu-smoke.sh`,
which builds that platform with the
development inputs (`scripts/tfm-build.sh --dev-inputs arm/mps2/an521`,
reusing the job's fetch), builds the non-secure smoke image
`test/tfm/ns_dice_smoke` against its `api_ns` export, signs it with TF-M's
wrapper and boots BL2, the secure image and the smoke image with
`scripts/tfm-qemu-run.sh`. The smoke calls `DEVICEID_PUB` and `ATTEST`
through `psa_call` and asks TF-M's attestation service for a token, which
must be refused. It passes only on `tfw-dice-smoke: PASS`, the key
matching the one `make tfm-smoke-expected` derives on the host from the
same development inputs. An image cannot hold its own hash, so the smoke
prints the evidence frame, and `scripts/tfm-smoke-attest-check.py` compares
the firmware hash in it with the one in the signed smoke image
(`make tfm-image-expected TFM_SIGNED=<signed image>`) and checks its
signature. CI's tfm-secure job runs the smoke.
profile_medium has no deterministic ECDSA (its P-256 signing is p256-m's
randomized one), which the partition signs with, so without it `ATTEST`
answers `TFW_ERR_CRYPTO`. For every platform, `scripts/tfm-build.sh`
passes `-DTFM_TF_PSA_CRYPTO_PLATFORM_EXTRA_CONFIG_PATH` with
`src/tz/tfm/crypto_extra_config.h` (`PSA_WANT_ALG_DETERMINISTIC_ECDSA`). TF-M v2.3.1 declares the variable empty
in `config/config_base.cmake:198` and reads it in
`secure_fw/partitions/crypto/CMakeLists.txt:129`, which turns it into
`TF_PSA_CRYPTO_USER_CONFIG_FILE` for TF-PSA-Crypto; the platform's
`platform/ext/target/arm/mps2/an521/config.cmake` does not set it.
`scripts/test_tfm_qemu_run.py` tests the run script with a stub QEMU.

Our firmware is TF-M's non-secure image on QEMU mps2-an521 (the STM32H573I-DK builds the same way with `BOARD=stm32h573i-dk`, its own map in `boards/stm32h573i-dk/board_profile.h`):
`make tfm-ns-image BOARD=mps2-an505 TFM_WORK=...` reads the non-secure
code and data region from the TF-M build in `TFM_WORK`
(`scripts/tfm-ns-layout.sh`, through the preprocessor with the build's
`CMakeCache.txt`), links the firmware there with `TFM_NS=1` (the DICE
partition's client answers the attestation commands), and signs its
`.bin` with `scripts/tfm-ns-sign.sh`: the build's `api_ns` export's
`wrapper.py`, layout, non-secure key and `spe_config.cmake` MCUboot
settings, as the smoke image is signed, writing
`TFM_WORK/tfw-ns/tfw_ns_signed.bin` and printing its SHA-256. The key is
the build's non-secure development key: never a provisioned one, and none of ours is made. It boots as
`scripts/tfm-qemu-run.sh bl2.axf tfm_s_signed.bin tfw_ns_signed.bin@<NS slot>`.
With `TFM_NS=1` the image runs Non-secure: its startup stops the
Non-secure watchdog (0x4008_1000), not the Secure one, and writes no SAU,
NSACR or Secure-alias SCB register. Under `TFM_NS=1`
`boards/mps2-an505/board_profile.h` uses the Non-secure aliases: it puts
TIMER0 at its Non-secure alias 0x4000_0000, the application region at
TF-M's `NS_CODE_START` (passed in as `TFW_MPS2_TFM_NS_CODE_START`), and
the platform block (0x281F_F000) and the image store (0x281B_D000,
264 KiB) at the top of TF-M's Non-secure data, 0x2810_0000 to
0x281F_FFFF (TF-M an521 `region_defs.h`, `target_cfg.c`); `RAM_END`
stops below them. The Secure aliases' plain NS twins would still fault:
0x2800_0000 is TF-M's Secure data and the SRAM3 MPC above 0x2820_0000 is
left Secure. `test_mps2_map_ns` and `test_mps2_map_s` (`make host-test`)
pin both maps. `TFM_NS=0` builds the Secure-alias map.

The wire run: the tfm-secure job's "Wire suite on our
non-secure image" step builds that image against the an521 tree and runs
`make integration-test-tfm-wire BOARD=mps2-an505 TFM_WORK=...`, which
boots BL2, the secure image and ours on one QEMU `mps2-an521`
(`test/integration/cortex-m/qemu_tfm_wire_test.sh`, the UART on a pty and
QMP on a socket, as `qemu_wire_test.sh`) and runs `make hw-test` with the
identity rows only: CAPS, the `ATTEST` evidence frame, `ATTEST_CERT` and
`ATTEST_CSR`. The frame and the certificate are verified against the
development DeviceID key `make tfm-image-expected` derives on the host
(`DEVICEID`), and the certification request against the certificate's
subject, the per-boot alias key, over the digest the same target derives
from the signed image (`CRI_DIGEST`). Then `TestTFMWire/enrol`
(`xkms/e2e/tfm_wire_test.go`) enrols the image through go-xkms, with the
signed image's own hash as the application reference (`APP_REFERENCE`). The
rows
it leaves out are named in the script's header with their reasons: the
soft and element tiers' refusals, the firmware-measurement row (BL2
measures the image here, not tfw-boot), `TestTFMWire/wire`, which the
certificate and request rows cover, and every non-identity row, which the
soft image runs. `scripts/test_qemu_tfm_wire_args.py` tests the script with a stub
QEMU. The image store, platform block and application region are in
TF-M's non-secure memory under `TFM_NS=1`, as above.

## Firmware update in the TF-M build

The update path of the `ota` row under TF-M ([plan](../plans/1692.md)) needs
four things of the build. `scripts/tfm-build.sh` runs
`scripts/tfm-fwu-facts.sh` on every `stm/stm32h573i_dk` and `arm/mps2/an521`
build. That script reads the exported `api_ns` tree
(`cmake/spe_config.cmake` and the headers under `interface/include`), prints
the facts, and fails the build with the missing one named. The table's middle
column is read from TF-M v2.3.1's source; whether a build has it is the
check's answer, in job `tfm-secure`.

| Need | In TF-M's source | The check refuses |
|---|---|---|
| The PSA Firmware Update API 1.0 | `interface/include/psa/update.h` declares the ten calls, `psa_fwu_query` to `psa_fwu_accept`, and eight component states, `READY` 0 to `UPDATED` 7. The largest write is `TFM_CONFIG_FWU_MAX_WRITE_SIZE`: 1024 bytes on both platforms | a call, a state or the largest write missing from the installed headers |
| The Firmware Update partition | `stm/stm32h573i_dk` turns it on. `arm/mps2/an521` does not, so `scripts/tfm-build.sh` passes the arguments that do | the partition off |
| A strategy that can revert | `stm/stm32h573i_dk` sets `SWAP_USING_SCRATCH`. `arm/mps2/an521` has the default, `OVERWRITE_ONLY`, which cannot revert, and a scratch area in its `flash_layout.h`; `scripts/tfm-build.sh` passes `SWAP_USING_SCRATCH` | any strategy but `SWAP_USING_SCRATCH` and `SWAP_USING_MOVE` |
| The component that is the non-secure image | With two images (`MCUBOOT_IMAGE_NUMBER`, the default) the secure image is component 0 and the non-secure image component 1, `FWU_COMPONENT_ID_NONSECURE`. With one image there is a single component, `FWU_COMPONENT_ID_FULL` | one image, or no `FWU_COMPONENT_ID_NONSECURE` |

TF-M accepts the partition only with `PLATFORM_HAS_FIRMWARE_UPDATE_SUPPORT`,
`TFM_PARTITION_PLATFORM` and `MCUBOOT_DATA_SHARING` on
(`config/check_config.cmake`); the first and the last are among the arguments
`arm/mps2/an521` is given. A platform `scripts/tfm-build.sh` does not name
builds with its own settings and without the check.

### The security counter

Read in TF-M v2.3.1 (`0b40d7806136baadf489febf8e2f91bf87aca63d`) and MCUboot
v2.4.0. MCUboot's counter for the non-secure image, `PLAT_NV_COUNTER_BL2_1`, is
the authority against a rollback. The update adapter, `src/tz/ota_fwu_psa.c`,
cannot read it, and holds an update against the number of the last confirmed
image instead.

| Fact | Read in |
|---|---|
| BL2 raises the counter to the running image's only when that image is confirmed (`image_ok`) or carries no swap trailer. A trial boot leaves it, so the earlier image can come back | MCUboot `boot/bootutil/src/loader.c`, `boot_update_hw_rollback_protection` |
| A boot whose counter update fails is an error of that boot | The same function |
| No partition may use BL2's counters: Protected Storage has its own, and a non-secure caller the non-secure ones | TF-M `platform/ext/common/template/nv_counters_template.c` and `platform/ext/target/rpi/rp2350/nv_counters.c`, `tfm_plat_nv_counter_permissions_check` |
| An equal counter is accepted | [MCUboot's design page](../reference/mcuboot/design.md), "Hardware-based downgrade prevention" |
| With a revert, the counter rises only after the new image's health check | [TF-M's rollback page](../reference/tf-m/secure_boot_rollback_protection.rst), "Boot flow with anti-rollback protection" |

Where the counter is kept decides how high it counts:

| Platform | Store | Highest number | Can it go back |
|---|---|---|---|
| `arm/mps2/an521` under QEMU | The default store, one bit a step in 64 bytes (`nv_counters_template.c`, `flash_otp_nv_counters_backend.h`), in emulated flash | 512; `TFW_FWU_COUNTER_MAX` is 511 | Yes: a new run starts from nothing |
| `stm/stm32h573i_dk` | The default store, in internal flash: one 8 KB sector and its backup (`flash_layout.h`) | 512; `TFW_FWU_COUNTER_MAX` is 511 | Not by software. A bench erase of the flash clears it |
| `rpi/rp2350` | OTP, one 16-bit half a step in 64 bytes (`nv_counters.c`, `rp2350_otp.c`) | 32 | **No** |

`TFW_FWU_COUNTER_MAX` has no default: a build that does not name it does not
compile. `OTA_END` refuses a number above it: once such an image is confirmed,
a counter the store cannot hold stops its boot. 511 leaves the last step free.

### A trial over a reset

After a reset the Firmware Update partition answers `psa_fwu_query` from the
image alone (`tfm_mcuboot_fwu.c`, `fwu_bootloader_get_image_info`):

| MCUboot's boot | State after it | Version it answers |
|---|---|---|
| Test swap: the new image runs, not confirmed | `TRIAL` | The new image's |
| The new image runs, confirmed | `READY` | The new image's |
| Revert: the trial was not confirmed, and the earlier image is back | `READY` | The earlier image's |
| The new image was not valid, and the earlier image still runs | `READY` | The earlier image's |

The last three are one state. The partition records no result of an update, as
[TF-M's page](../reference/tf-m/tfm_fwu_service.rst), "Limitations of current
implementation", says, and a component with volatile staging returns to `READY`
(PSA Firmware Update API 1.0.0, "Component with volatile staging"). So the
adapter keeps one record in Internal Trusted Storage
(`src/tz/ota_fwu_record.c`), written before the install, and settles it at the
start against the state and the version. `OTA_INFO` reports from it.

- An image that was flashed without `image_ok` also answers `TRIAL`. With no
  record that names it, it is not a trial of the update path, and
  `OTA_CONFIRM` does not take it.
- `psa_fwu_accept` sets `image_ok` (`fwu_bootloader_mark_image_accepted`). The
  counter rises at the next boot, but the floor moves at the confirm, so no
  older image comes in between.
- The version is the MCUboot header's: major, minor and revision, read as one
  number of 8, 8 and 16 bits.

## Remaining work

1. **Silicon**: the SE052F (row `secure-element-se05x`),
   the i.MX 95 M7 (row `imx95`; trusted-imx95 must first give the M7 its
   logical machine, console and boot-container slot) and the NUCLEO-H563ZI
   (row `stm32h5`), each `make board-record` before any write and its run
   recorded on the board's bench page. Needs hardware and other rows. The
   STM32H573I-DK's TF-M run is in the TF-M section above.
2. **Owner decisions**: the open question below (soft-float on FPU parts),
   and #15's F3, the
   `docs/multi-arch/architecture.md` §6 change with the `cortex-m` and
   `stm32h5` SPEC rows; the SPEC status change is the owner's.

## Invariants

- **No `#if` outside the places [the reference-part
  ADR](adr-reference-part-and-emulation.md#context) lists.** The port adds none:
  every Cortex-M file is selected by `ARCH` and `SOC` in the make files, and
  `make lint-conditionals` holds it.
- **One reset path.** The vector table and the reset handler are
  `hal_early.c`, linked by both images. The reset handler touches no global
  until it has copied `.data` and zeroed `.bss`; the SoC's
  `tfw_cm_soc_early` (watchdog disarm) must touch none either.
- **Two images, one address formula.** The handoff block, the reset marker,
  the fault record and the stack top come from `RAM_END` by one formula in
  `mk/arch/cortex-m.mk`, and both links take them as symbols. Neither image's
  reset handler copies or zeroes them (`NOLOAD` sections).
- **The reset marker outlives one reset only.** Whoever causes a reset writes
  it first (`TFW_CM_MARK_WATCHDOG` when the watchdog is armed,
  `TFW_CM_MARK_RESETREQ` before AIRCR.SYSRESETREQ, `TFW_CM_MARK_PANIC` from
  the fault handler); the next reset handler reads and clears it, and
  `hal_reset_decode.h` maps it to `WATCHDOG`, `SOFTWARE` or `PANIC`. Anything
  else reads as power-on.
- **tfw-boot enables no interrupt.** Its UART polls and it starts no timer,
  so its vector table has no live entry the application could inherit, and
  the jump has only the UART to turn off. On mps2 it is pinned twice: end to
  end in QEMU, and on the host by
  `boot/hal/cortex-m/mps2/test/test_boot_mps2_uart.c`, whose register model
  holds UART0 alone and fails any interrupt enable written to CTRL, even one
  cleared again, under each refusal (baud 0, a divisor under 16, TX or the
  hand-over on a UART never enabled, RX with nothing waiting).
- **The UART's first byte is written by `tfw_hal_uart_tx_try`.** The CMSDK
  UART interrupts when a byte leaves its one-byte buffer, not while it is
  empty, so `tx_busy` and the ring are read under the one critical section in
  the file. A full receive ring drops the byte; the framer resynchronises.
- **No `delay()`.** `tfw_hal_delay_us` counts SysTick's current value across
  reloads and is for bus bit timing only.
- **No allocator.** `tfw_hal_free_ram` measures from `__heap_start` to the
  stack.

## The toolchain

`docker/packages.txt` lists the Debian packages the devcontainer and the CI
image install:

| Package | For |
|---|---|
| `gcc-arm-none-eabi` | the compiler |
| `binutils-arm-none-eabi` | assembler, linker, `objcopy`, `nm`, `size` |
| `libnewlib-arm-none-eabi` | newlib-nano (`-specs=nano.specs -specs=nosys.specs`) |
| `qemu-system-arm` | the `mps2-an505` and `mps2-an500` machines |

`mk/arch/cortex-m.mk` checks for each tool only when a recipe needs it, so
`make board-tiers` and `make firmware-srcs` still answer for every board on a
host without the toolchain. A build that needs it stops with an error that
names the packages.

Flags: `-mcpu=$(CPU) -mthumb -mfloat-abi=soft`, `-Os -flto` with section GC,
`-nostartfiles` (the HAL is the startup code).

## `lint-arch-leak`

`mk/host.mk`'s `lint-arch-leak` keeps each architecture in its own
directories. Every `.c` and `.h` under `src`, `boot`, `tools`, `include` and
`test` is stripped of comments by the preprocessor (`-fpreprocessed -dD`) and
matched against two patterns, and a second pass checks for ESP-IDF names
(below):

- `ARCH_LEAK_PAT`, the AVR's: `<avr/`, `F_CPU`, `MCUSR`, a bare `PROGMEM`.
  Exempt: `src/hal/avr/`, `boot/hal/avr/`.
- `ARCH_LEAK_CM_PAT`, the Cortex-M's: `cm_regs.h`; CMSIS headers
  (`core_cm*.h`, `cmsis_*.h`); the `tfw_cm_*` helpers; `TFW_CM_REG`,
  `TFW_CM_VTOR`, `TFW_CM_AIRCR*`, `TFW_CM_SYST_*`, `TFW_CM_NVIC_*`; `SCB`,
  `NVIC`, `SysTick*`; `__DSB`, `__ISB`, `__DMB`, `__WFI`, `__WFE`,
  `__disable_irq`, `__enable_irq`; and an asm string beginning `dsb`, `isb`,
  `dmb`, `wfi`, `wfe`, `cpsie`, `cpsid`, `msr` or `mrs`. Exempt:
  `src/hal/cortex-m/`, `boot/hal/cortex-m/`, `test/model/cortex-m/`.

`include/tfw/progmem.h` and `test/mock/avr_regs/` are exempt from both. The
second pass keeps ESP-IDF includes and names (`ARCH_LEAK_ESP_INC`,
`ARCH_LEAK_ESP_PAT`) out of `src`, `boot`, `include`, `tools` and `boards`.
Exempt: `src/hal/esp32/`, `boot/hal/esp32/`, `src/third_party/` and each board
whose `profile.mk` sets `ARCH := esp32`. A board constant such as
`TFW_CM_PLATFORM_BASE` is board data and is not matched.
`lint-arch-leak-selftest` plants each leak in a temporary tree and checks the
gate fails on it, and that prose in a comment and the exempt directories pass.

## `progmem.h` and far reads

`include/tfw/progmem.h` is the one toolchain shim. Off AVR, `TFW_PROGMEM` is
empty and the `tfw_pgm_*` reads are plain dereferences. The far reads,
`tfw_pgm_far_u8` and `tfw_pgm_far_u32`, are `volatile` dereferences. Two
tables tfw-boot holds, the P-256 key slot (`boot/verify/p256_key_slot.c`) and
the UDS (`boot/tier/cdi_soft.c`), are built all `0xFF` and written into the
image after the link. Under `-Os -flto` a plain read of a `const` table with a
visible initialiser folds to the initialiser, so the "erased" check would
become a constant and the provisioned bytes would never be read. AVR's ELPM
does not have the problem.

## The MPS2 peripherals and feature rows

**I2C.** `src/hal/cortex-m/mps2/hal_bus.c` is an I2C master bit-banged over
the shield 0 SBCon, a block of two open-collector lines (Arm DUI 0224I, 4.19).
`sbcon.c` is the only file that touches its registers. The base is in the
board profile: `0x4020C000` on mps2-an505 (AN505, DAI 0505B) and `0x40029000`
on mps2-an500 (AN500, DAI 0500B). QEMU's `mps2-tz.c` and `mps2.c` put the
block at the same addresses. A NACK on the address or on a data byte returns
`TFW_ERR_NACK`. SDA held low through nine recovery clocks, or SCL held low
past the stretch limit, returns `TFW_ERR_TIMEOUT`. These are the AVR TWI
driver's codes, but here a data NACK also sends STOP. The files link with
`src/caps/bus.c` only when a bus is on (`ARCH_BUS_SRCS` in
`mk/arch/cortex-m.mk`). `TFW_FEATURE_I2C` stays 0 by default, so the images
below do not report CAPS bit 7. `I2C=1` turns it on (`TFW_CM_I2C` in the
board profile, `I2C` in `BOARD_FEATURES_ON`). mps2-an505's row with the bus
on is `atecc608a:I2C=1` (`make firmware BOARD=mps2-an505 CRYPTO=atecc608a
I2C=1`), and `soft:I2C=1` beside it builds the image the QEMU wire row runs,
so `firmware-matrix` size-checks it too; mps2-an500 has no element, so its
row is `soft:I2C=1` alone. The SBCon has
no select, so neither pin table changes. 1-Wire is the same `hal_bus.c`,
bit-banged on GPIO block 0 bit 0 as pin 3 in the `ONEWIRE=1` row (below); any
other pin is `TFW_ERR_RANGE`. `test/unit/test_mps2_bus.c` runs the master against a
simulated bus and device in `make host-test`. The QEMU I2C wire row
boots each board's soft image with `I2C=1` and runs `TestQEMUI2CXfer`
(`sdk/go/cmd/tfwctl/i2c_qemu_test.go`): `mps2.c` and `mps2-tz.c` attach no
device to the SBCon's bus, so `hw/i2c/bitbang_i2c.c`'s address byte finds
none in `hw/i2c/core.c`'s `i2c_start_transfer` and leaves SDA high on the
ninth clock. Every transfer at `0x50` returns `TFW_ERR_NACK`, as a write, a
read and at 400 kHz; `0x60` is refused as `TFW_ERR_PROTECTED_REGION` and
`0x80` as `TFW_ERR_RANGE`.

**SPI.** The same `hal_bus.c` is an SPI master on the shield 0 SPI, an Arm
PrimeCell SSP (PL022, Arm DDI 0194H). `pl022.c` is the only file that touches
its registers and the FPGA I/O block's MISC register. The image does not wire
the PL022's own select to the shield: MISC bit 8, `SHIELD0_SPI_nCS`, is the
select (AN505 4.6 and Table 4-5; AN500 3.7 and Table 3-6, MISC at `+0x4C` in
both). The base is in the board profile: `0x4020A000` on mps2-an505 (AN505
Table 3-7) and `0x40026000` on mps2-an500 (AN500 Table 3-1). `SPI_CONFIG`'s
mode is SSPCR0's SPO:SPH. Its divisor, AVR's SPR1:SPR0, becomes a prescale of
2 times 1 + SCR, for 4, 16, 64 or 128 (DDI 0194H, Table 3-2). The PL022 shifts
the most significant bit first only, so least-significant-first reverses each
byte in software. The select is released before init touches the port, as on
AVR. A transfer accepts one select, pin reference port 1 bit 8 (MISC bit 8);
any other is `TFW_ERR_BAD_PIN`. A frame not done in 2000 µs releases the
select and returns `TFW_ERR_TIMEOUT`. `pl022.c` joins `ARCH_BUS_SRCS`, so the
`atecc608a:I2C=1` row links it too; the first SPI command sets the port up.
Both board tables name the select as pin 2, port 1 bit 8, flagged digital
(it is driven as a digital output); `hal_gpio.c` still refuses port 1, so `PIN_MODE` and `DIGITAL_WRITE` cannot reach
it, and `SPI_XFER` takes an unclaimed select. `TFW_FEATURE_SPI` is 0 by
default and 1 with `SPI=1` (`TFW_CM_SPI` in the board profile, `SPI` in
`BOARD_FEATURES_ON`), which links the bus. Each board has the row
`soft:SPI=1` (`make firmware BOARD=mps2-an505 CRYPTO=soft SPI=1`).
`test/unit/test_mps2_bus.c` runs the master against a modelled PL022 in
`make host-test`; `test/unit/test_mps2_spi_row.c` builds mps2-an505's
`SPI=1` profile and table, checks CAPS reports SPI alone, and sends an
`SPI_XFER` on pin 2 from `src/caps/bus.c` to a modelled device. QEMU's
`mps2-tz.c` puts a PL022 at `0x4020a000` ([ADR #14](adr-reference-part-and-emulation.md),
"Peripherals") and `mps2.c` the AN500's at `0x40026000`, with MISC at
`+0x4c` in `mps2-fpgaio.c`. The QEMU SPI wire row runs
`TestQEMUSPIXfer` on both boards: every byte reads back `0x00`, and pin 0 is
refused as `TFW_ERR_BAD_PIN`.

**PWM, tone, pulse and 1-Wire.** Each is off by default and is a
`soft:<FLAG>=1` row in `BOARD_ROWS` on both boards, which `firmware-matrix`
size-checks; each flag sets a `TFW_CM_*` define in the board profile that turns
its `TFW_FEATURE_*` on, and each has a QEMU wire row that boots the base row's
tfw-boot with the application built with the flag
(`test/integration/cortex-m/qemu_wire_test.sh`). `PWM=1` (`TFW_CM_PWM`,
`TFW_FEATURE_PWM`) is software PWM on the CMSDK dual timer
(`src/hal/cortex-m/mps2/hal_pwm.c`) on the two LEDs, pins 0 and 1;
`cortex-m-qemu-pwm-wire` runs `TestQEMUPWMWrite`, `PWM_WRITE` at 0, 128 and
255 on pin 0 and the refusal on pin 2, which has no PWM row. `TONE=1`
(`TFW_CM_TONE`, `TFW_FEATURE_TONE`) is the tone on LED1, pin 1, toggled from
the CMSDK timer TIMER0's interrupt (`src/hal/cortex-m/mps2/hal_tone.c`);
`cortex-m-qemu-tone-wire` runs `TestQEMUTone`: `TONE` and `NOTONE` answer OK
and a frequency above the driver's bound is refused, and QEMU does not measure
the pin. `PULSE=1` (`TFW_CM_PULSE`, `TFW_FEATURE_PULSE`) is `PULSE_IN` and
`PULSE_CAPTURE` on SysTick (`src/hal/cortex-m/hal_pulse.c`);
`cortex-m-qemu-pulse-wire` runs `TestQEMUPulseTimeout`: both on a pin QEMU does
not drive, so each times out. `ONEWIRE=1` (`TFW_CM_ONEWIRE`,
`TFW_FEATURE_ONEWIRE`) is 1-Wire bit-banged on GPIO block 0 bit 0 (`hal_bus.c`,
`gpio_line.h`), added to the pin table as pin 3; `cortex-m-qemu-onewire-wire`
runs `TestQEMUOneWire`: the 1-Wire verbs on that line, which QEMU leaves
unimplemented, so it reads low. The tests are in `sdk/go/cmd/tfwctl/`
(`pwm_qemu_test.go`, `tone_qemu_test.go`, `pulse_qemu_test.go`,
`onewire_qemu_test.go`).

**Version 3 of the claims set.** `cortex-m-qemu-v3-wire` boots the base row's
tfw-boot with the mps2-an505 application built with `ALIAS_UCCS_V3=1`
([row `manifest-device-layers`](../manifest-device-layers/engineering.md)). The
board sets `HSM := 1`, so the certificate also carries the digest of the
security-event record. The row runs `TestFirmwareAliasCarriesTheRecordDigest`,
which compares that digest with the record the device answers, and
`TestQEMUVersion3NamesTheRunningFirmware` (`device_layers_qemu_test.go`): the
one layer is `fw`, with the measurement the device's `ATTEST` evidence names.
`mps2-an500` links no alias certificate, so it has no such row.

The OPTIGA Trust M tier's Cortex-M cost: mps2-an505 carries `optiga:I2C=1` in
`BOARD_ROWS` beside `atecc608a:I2C=1`, as the ATmega2560 carries
`optiga:ETH=1` and `optiga:ETH=0`. `make firmware-matrix` size-checks the row
against `FLASH_BUDGET` and `RAM_BUDGET`, and its flash and RAM against the soft
image's are the tier's cost on a Cortex-M. `test/unit/test_mps2_optiga.c` runs
the OPTIGA transport on this I2C master over a simulated SBCon. The tier stays out of
`BOARD_TIERS`: which boards it fits is open question 5 of
[`adr-optiga-trust-m-onboarding.md`](../multi-arch/adr-optiga-trust-m-onboarding.md).

## The image store

QEMU models no SPI NOR on either MPS2 machine. What it does model is RAM
that its reset leaves alone: `hw/core/loader.c`'s `rom_reset` copies back
only the blobs it loaded from the ELF or raw images. The code bank is 4 MiB
on both boards (SSRAM-1 and -2 at `0x38000000` on AN505, `hw/arm/mps2-tz.c`;
SSRAM1 at `0` on AN500, `hw/arm/mps2.c`), and the images use 160 KiB of it.
The rest keeps what was written into it across a reset. It is lost only when
QEMU itself is restarted. The platform block lives in that remainder
(`TFW_CM_PLATFORM_BASE`), and the store does too:

| Board | Base | Size | Layout (offsets) |
|---|---|---|---|
| mps2-an505 | `0x38200000` | 264 KiB | STAGE `0x000000` 128 KiB, MANIFEST `0x020000`, PREV `0x021000` 128 KiB, MARK `0x041000` |
| mps2-an500 | `0x00200000` | 264 KiB | the same |

Two drivers serve the same span. `src/store/mem.c` is the application's side
of `src/core/ota_store.h`. It sits in `src/store/` beside `spi_nor.c` because
`mk/firmware.mk` selects the store as `src/store/$(OTA_STORE).c`.
`boot/hal/cortex-m/boot_ota_store_cortex-m.c` is tfw-boot's side: it answers
the five SPI NOR opcodes that `boot/boot_stage.c` sends (JEDEC ID, status,
write enable, read, page program) and refuses any other. Both keep a NOR's
rules: an erase sets a whole 4 KiB sector to `0xFF`, and a write or a program
only clears bits. A stager that forgot an erase would therefore fail here as
it fails on a real part. `test/unit/boot/test_store_mem.c` runs both drivers
over one host array.

### Two slots

`BOOT_AB=1` builds both MPS2 boards with two slots, swap-move as on the
ATmega2560 (decision 7 of [`../ota/adr-ota-image-format-and-trust.md`](../ota/adr-ota-image-format-and-trust.md), `boot/boot_swap.c`): the stager writes the
secondary, tfw-boot swaps it into the primary for a trial, OTA_CONFIRM
settles it, and a trial that is not confirmed swaps back at the next reset.
The application goes to `build/<board>/soft-stage-ab` (`OTA_STAGE=1` and
`BOOT_AB=1` each name the directory), beside the single-slot build's;
`make firmware-dir` prints it. The slot map is `boot/hal/cortex-m/boot_slots.h`
and its writer `boot/hal/cortex-m/mps2/boot_flash.c`;
`test/unit/boot/test_boot_slots_mps2.c` `test_no_two_regions_overlap` holds it.
`mk/boot.mk` carries the row per board as `mps2-an505:soft:soft:p256-soft:0:1:ab`
(and `mps2-an500`'s), P-256 verify as on every row; `:ab` is `BOOT_AB=1`.

Both slots and the platform block must be memory that QEMU does not load,
or its reset would put them back. QEMU therefore loads the application and
the platform block at factory copies, and tfw-boot copies each one to its
home once while that home is blank (QEMU starts every RAM zeroed,
`boot/hal/cortex-m/boot_factory.c`), as a programmer would on a part with
flash. A reset after that puts back only the factory copies, which nothing
reads again.

| mps2-an505 | mps2-an500 | Span | Holds |
|---|---|---|---|
| `0x38000000` | `0x00008000` | 128 KiB | factory application: loaded, put back on reset |
| `0x38040000` | `0x00040000` | 128 KiB + 512 B | primary slot: the image that runs |
| `0x38060200` | `0x00060200` | 128 KiB | secondary slot: where the stager writes |
| `0x38200000` | `0x00200000` | 264 KiB | the image store, as above |
| `0x383FE000` | `0x003FE000` | 4 KiB | factory platform block: loaded, put back on reset |
| `0x383FF000` | `0x003FF000` | 4 KiB | platform block; the swap record at `0x0E0` and OTA_CONFIRM's request at `0x0EA` past it |

A slot moves in 256 units of 512 bytes (`TFW_SWAP_UNIT`), so the swap
record's one-byte step still covers it. `src/hal/cortex-m/hal_eeprom.c` lets
the application write the platform window past the block, which is where
OTA_CONFIRM's request goes. A write into the block itself is refused.

The A/B build has a QEMU wire run of its own. On both boards,
`make integration-test-cortex-m-wire` runs `cortex-m-qemu-ab-wire` after the
store row. CI's image job runs that target. It builds the A/B stager
(`OTA_STAGE=1 BOOT_AB=1`) and the `…:0:1:ab` tfw-boot. `cm_image` signs that
same application three times: as `app.bin` at version 1, and tagged as
`staged.bin` at version 2 and as `below-floor.bin` at version 1. The tag is
16 bytes after the image's last byte, so each staged copy measures apart from
the running one. `qemu_wire_test.sh … ab` then starts one QEMU per test, from
the factory copies. Every reset is QMP's `system_reset`, so the slots and the
block carry over from one boot to the next. Each test lives in
`sdk/go/cmd/tfwctl/ota_ab_qemu_test.go`, under the `qemu` build tag:

| Test | What it checks |
|---|---|
| `TestQEMUABInfo` | OTA_INFO 0 is 2 slots, active 0, GOOD, no flags, floor 0. OTA_INFO 1 is an empty store (IDLE). Slot 2 is refused with `ERR_RANGE`. |
| `TestQEMUABConfirm` | Stage, OTA_AUTH and OTA_ACTIVATE put `staged.bin` at PENDING version 2 in slot 1. The reset runs it on trial (TRIAL, flag `0x04`), and OTA_CONFIRM is accepted. The next reset keeps it at GOOD, floor 2, and so does the reset after that. |
| `TestQEMUABRollback` | The same trial, with no confirm. The reset swaps the factory image back in, at GOOD, flag `0x01` (fell back) and floor 0. Slot 1 is FAILED, and OTA_CONFIRM is `ERR_BAD_STATE`. |
| `TestQEMUABFloor` | The confirm as above, then `below-floor.bin` is staged and activated (PENDING version 1). tfw-boot refuses it at the reset (`tfw_boot_rollback_permit`). The confirmed image runs on at GOOD, no flags, floor 2, and OTA_CONFIRM is `ERR_BAD_STATE`. |
| `TestQEMUABWatchdog` | The same trial, which then stops petting: through the gdbstub, the test points the PC at the running table's NMI vector, `tfw_cm_unhandled`. The CMSDK watchdog's first expiry raises the NMI and the second resets the core, 8 s after the last pet. SYS_INFO reads `WATCHDOG` (4). The factory image runs again at GOOD, flag `0x01`, and slot 1 is FAILED. |

The refusal is tfw-boot's alone, so no status on the wire carries it. What
the host sees is the image that keeps running and a floor that stays at 2.
Each A/B board profile gives the trial a 60 s deadline
(`TFW_OTA_TRIAL_TIMEOUT_S`), as on every board with a trial. The tests reset
long before it runs out. The single-slot builds keep their rows and refusals
([below](#why-some-ota-rows-are-refused)).

The `TestEthernet*` rows need `HW_ETH` and a network block, and neither MPS2
board has one.

QEMU has no i.MX 95, so this proves the core, tfw-boot and the wire on a
32-bit core, never a vendor SoC. The i.MX 95's Cortex-M7 is the board
`frdm-imx95-m7` (SPEC row `imx95`). `firmware-matrix` builds it, but nothing
runs it. Its map and SoC directory are in
[`../imx95/engineering.md`](../imx95/engineering.md#9-the-board-as-built-frdm-imx95-m7).

## Tests

| Test | Target | What it pins |
|---|---|---|
| `test/unit/test_board_mps2-an505.c`, `test_board_mps2-an500.c` | `make board-sweep` | each board's id and name; three pins, the two LEDs on port 0, bits 0 and 1, and the shield 0 SPI select; no ADC or PWM on any pin; a pin past the table is `TFW_ERR_BAD_PIN` |
| `test/unit/test_mps2_bus.c`, `test_mps2_spi_row.c` | `make host-test` | the I2C driver over a simulated SBCon; the SPI=1 row's bus table |
| `test/integration/cortex-m/qemu_test.sh` | `make integration-test-cortex-m` | genuine image answers `CAPS` across a soft reset; tampered and other-key images stay silent with QEMU still up; with no platform block tfw-boot refuses and sends an EVENT carrying `TFW_ERR_NOT_PROVISIONED`; the `hsm-*` cases where `HSM=1` |
| `test/integration/cortex-m/qemu_wire_test.sh` | `make integration-test-cortex-m-wire` | the tfwctl wire suite and the QEMU rows per board ([the wire suite on QEMU](#the-wire-suite-on-qemu)) |
| `test/integration/cortex-m/qemu_tz_test.sh` | `make integration-test-cortex-m-tz`, which `make integration-test-cortex-m` ends with | the `TZ=1` split on mps2-an505: the secure image enters the non-secure one, a call through the NSC veneer returns, a non-secure read of secure SRAM is a SecureFault |
| `scripts/test_qemu_tz_run.py` | `make scripts-test` | what `qemu_tz_test.sh` refuses; `make integration-test-cortex-m` builds the split for the NUCLEO-H563ZI and runs it on mps2-an505 |
| `scripts/test_tz_size_check.py` | `make scripts-test` | what `make tz-size-check` refuses, on mps2-an505 with a stub compiler and `nm`: in the secure or the non-secure image, an `nm` that fails, a missing `__tz_` symbol, and a use past its region; two images inside their regions pass |
| `scripts/test_qemu_wire_args.py` | `make scripts-test` | the modes `qemu_wire_test.sh` accepts |
| `firmware-matrix` | `make build` | both boards' rows build with every other board |

**The emulation test.** `make integration-test-cortex-m`
(`mk/arch/cortex-m-targets.mk`) runs the same test on each board, in
`qemu-system-arm -M mps2-an505` and then `-M mps2-an500`
(`integration-test-cortex-m-<board>` runs one). The signer
`test/integration/cortex-m/cm_image.c` provisions a fresh key and UDS into
tfw-boot and signs the application. `test/integration/cortex-m/qemu_test.sh`
runs a QEMU per case on each board:

- the signed image answers CAPS (the board's id, tier 1), takes a soft reset
  and answers again;
- a tampered image stays silent for a bounded window with QEMU still up;
- an image signed with another key does the same;
- with no platform block, tfw-boot refuses and sends an EVENT carrying
  `TFW_ERR_NOT_PROVISIONED`;
- where the image links the tamper-response engine (mps2-an505), the `hsm-*`
  cases run on the sets `hsm_sets.c` writes.


How the boot test works:

1. `cm_image` is built for the host with the board's profile, linking
   tfw-boot's own `boot_image.c`, `boot_platform.c`, SHA-256 and micro-ecc.
2. `cortex-m-qemu-image` converts both ELF files to raw images with `objcopy`
   and lists tfw-boot's symbols with `nm`. QEMU loads raw blobs because the
   signer edits both images.
3. `cm_image` makes a fresh P-256 key pair and UDS on every run (no private
   key or device secret is in the tree), writes them into tfw-boot's slots
   found by symbol, signs the application as the simavr harness does, and
   writes `app.bin`, `app-tampered.bin`, `app-otherkey.bin`, `platform.bin`
   and `addrs.env`.
4. `qemu_test.sh` starts each QEMU daemonized with the UART on a Unix socket
   and the blobs loaded at the addresses in `addrs.env`. `wirecheck`
   (`test/integration/esp32/wirecheck`) dials it with a bounded wait. Nothing
   sleeps.

CI runs both boards in the Cortex-M job (`cortex-m`), in the toolchain image,
as their own steps: `make firmware` and `make bootloader` for each board, then
`make integration-test-cortex-m (toolchain image)` and
`make integration-test-cortex-m-wire (toolchain image)`. Neither is in
`make ci`, so a red Cortex-M boot shows as its own step. `firmware-matrix`
builds both boards with the rest. The Arm toolchain and QEMU are in
`docker/packages.txt`.

### The wire suite on QEMU

`make integration-test-cortex-m-wire` (one board:
`integration-test-cortex-m-wire-<board>`) runs the `tfwctl` end-to-end rows
(`TestFirmware*`, which `hw-test` points at a board) on both boards, as the CI
step `make integration-test-cortex-m-wire (toolchain image)`.
`test/integration/cortex-m/qemu_wire_test.sh` boots the same signed image
with `-serial pty -qmp unix:<socket>,server=on,wait=off`; `qmp_pty.py` reads
the pty's path from QMP's `query-chardev`; then `hw-test` runs with `PORT` set
to the pty and `HW_RESET=qmp:<socket>`, so the seam, `sdk/go/internal/peer`,
resets the guest with `system_reset` where it pulses DTR on a real board, and
opens the pty without asking for modem lines, which a pseudo-terminal does not
have. The start wait after the reset is the same. `peerBoards` in
`e2e_pins_test.go` has a row for each MPS2 board (two LEDs, outputs only, and
the SPI select as pin 2). A row whose family the board lacks would fail, naming
it (#7), so the script leaves it out of the board's run by name. That covers
ADC, PWM, I2C, SPI, 1-Wire and pulse, and the alias certificate, operator
session and CSR, and the OTA and app rows the image has no stager or application
for. Every wait is bounded, and the script's trap kills QEMU on every exit.

The script boots each board for the suite twice, and twice more for the reset
cause and the fault below; mps2-an500 boots three more times for its MPU rows.
Every boot uses the soft-tier image
(`CRYPTO=soft SOFT_ID=p256`, CAPS tier 1), which is the one tier both boards
build:

1. **`boot.bin`** is provisioned: `cm_image.c` patches a random UDS into it.
   This boot runs the rows the table [below](#the-suite-rows-per-board) marks
   as run, except those it puts on `boot-unprovisioned.bin` or on the staging
   image, and passes
   `DEVICEID`, the soft root's key from `addrs.env`, so the identity rows
   can verify against it.
2. **`boot-unprovisioned.bin`** is the same boot with its UDS slot left
   erased. It runs `TestFirmwareAttestRefusedUnprovisioned`, which
   needs a device that has not been provisioned: the soft root reports
   NOT_PROVISIONED and the application refuses ATTEST. On mps2-an505 it also
   runs the two rows of a device that issues no certificate and no CSR
   (`SoftwareTierStillCannotIssueACertificate`,
   `AttestCSRReportsADeviceThatCannotIssueOne`).

### The state dump of a failed row

A row that fails leaves its guest's state at the end of the boot's
`wire-<name>.qemu.log`, the log its failure line names. Before QEMU is
stopped, `qmp_regs.py` asks QMP's `human-monitor-command` for these, then
the gdbstub for the special registers, with one 5 s bound across them all:

- `info registers`: the PC, and XPSR's handler or thread mode;
- the SCB words: ICSR (whole), VTOR, AIRCR, SCR, CCR, SHPR1-3, SHCSR, CFSR,
  HFSR, DFSR, MMFAR, BFAR and DHCSR;
- the NVIC's enabled, pending and active words, and the priorities of
  interrupts 0 to 47;
- SysTick, and its Non-secure bank through the `0xE002E010` alias (the an500's
  Cortex-M7 has none, and QEMU says it cannot access the memory);
- 32 words at the stack pointer;
- UART0's STATE, CTRL and INTSTATUS (`QEMU_UART` in `profile.mk`; DATA is
  never read, since reading it takes the byte);
- by symbol from the image's ELF (`elf=` and `sym=`): the receive ring
  (`rx_head`, `rx_tail`, `rx_buf`, `rx_dropped`), the transmit ring, `ticks`,
  the framer (`transport`) and the stager (`state`, `total`, `received`);
- the board's RAM (`RAM_BASE`, `RAM_BUDGET`);
- last, PRIMASK, BASEPRI, FAULTMASK and CONTROL (and their `_s`/`_ns`
  banks on the Cortex-M33). `info registers` has none of them and they have no
  address, so HMP `gdbserver` starts QEMU's gdbstub on `<qmp socket>.gdb` and
  the script reads them over the GDB remote protocol, by the regnum the
  stub's `m-system` and `secext` features give each.

A guest that stopped answering then shows where it stopped. A PC in
`tfw_cm_unhandled` in handler mode is the NMI (the watchdog's first expiry),
or SecureFault or an unused vector; the IPSR names which. A HardFault, MemManage,
BusFault or UsageFault does not park there: it resets with the
panic marker ([below](#the-reset-cause)), so the dump shows a fresh boot and the next SYS_INFO
reads `PANIC`. The faulting frame's PC, LR and xPSR survive that
reset in `tfw_cm_fault_frame`, which the dump reads by symbol. A PC
in thread mode in the main loop means the guest was still running and the frame
was lost. An exception VECTPENDING names, not taken in thread mode with no
active exception, means PRIMASK is 1, BASEPRI is at or above its priority, or
FAULTMASK is 1: the special registers line says which. On the an505 the NVIC's
IRQ 42 is UART0's combined interrupt, which the firmware never enables: it is
pending after any UART traffic. Receive and transmit are IRQs 32 and 33 (0 and
1 on the an500).

For a hang with the main loop alive and every mask clear, each value below
decides one hypothesis (ARMv7-M ARM DDI 0403E: B1.5.4 priority and
preemption, B3.2.4 ICSR, B3.2.5 VTOR, B3.2.6 AIRCR, B3.2.12 SHPR3, B3.3.3
SYST_CSR, C1.6.2 DHCSR; ARMv8-M ARM DDI 0553 for STTNS, BFHFNMINS and the
banked SysTick; the CMSDK UART is DDI 0479, 4.3):

| Hypothesis | Decided by |
|---|---|
| A receive ring too small for a frame | `rx_dropped` non-zero; `rx_head - rx_tail` at the ring's size less one |
| An active exception holding the priority | ICSR VECTACTIVE non-zero or RETTOBASE 0; a bit set in IABR |
| SysTick's priority masked | SHPR3 bits 31:24 against the active exception's, from SHPR or IPR |
| A stale vector table | VTOR not the running slot's base (`APP_BASE`) |
| The other security state's SysTick | AIRCR.BFHFNMINS, ICSR.STTNS, and which bank's CSR has ENABLE and COUNTFLAG |
| A debugger's hold | DHCSR C_HALT or C_MASKINTS set |
| A byte the UART lost | STATE RXOVR (bit 3) set, or RXFULL (bit 1) set with RX enabled in CTRL and INTSTATUS RX set |
| A host-side framing or timeout fault | the ring and framer empty and idle, `rx_dropped` 0: the bytes never arrived |

QEMU's CMSDK UART offers the next byte as soon as the guest reads DATA, with
no baud rate between them. The MPS2 profiles therefore size the receive ring at
128 (`TFW_UART_RX_RING`), `hal_uart.c` asserts that it holds `TFW_MAX_FRAME`,
and `rx_dropped` counts any byte a full ring still refuses.

### The reset cause

A third boot of `boot.bin`, `reset`, runs `TestQEMUResetCause`
(`sdk/go/cmd/tfwctl/reset_qemu_test.go`), the reset-cause path §3 of
[`adr-reference-part-and-emulation.md`](adr-reference-part-and-emulation.md) names. RESET mode 0 ends in `tfw_cm_system_reset`, which writes the
reset-request marker into SRAM and sets `AIRCR.SYSRESETREQ`; QEMU's armv7m
NVIC (`hw/intc/armv7m_nvic.c`) turns that into a system reset, which leaves
the SRAM as it was (`hw/core/loader.c`'s `rom_reset` reloads only the images
QEMU loaded). tfw-boot's reset handler reads the marker, clears it, decodes it
through `src/hal/cortex-m/hal_reset_decode.h` and hands the cause to the
application. SYS_INFO reports `POWER_ON` (1) after QMP's `system_reset`,
which writes no marker; `SOFTWARE` (5) after RESET; and `POWER_ON` again after
the next QMP reset.
`test/unit/test_cm_reset_cause.c` pins the table on the host.

A fourth boot of `boot.bin`, `fault`, runs `TestQEMUFaultPanic`
(`sdk/go/cmd/tfwctl/fault_qemu_test.go`), the HardFault path §3 of
[`adr-reference-part-and-emulation.md`](adr-reference-part-and-emulation.md) names. The HardFault, MemManage, BusFault and UsageFault vectors go to
`tfw_cm_fault`, which writes the panic marker and asks for the same
`AIRCR.SYSRESETREQ` reset; tfw-boot decodes it as `PANIC` (6), the wire's
value for a reset the image's fatal-error handler took. MemManage, BusFault and
UsageFault are not enabled in SHCSR, so each escalates to HardFault (ARMv7-M
ARM DDI 0403E, priority escalation); the NMI still parks in `tfw_cm_unhandled`, so the
watchdog's second expiry resets with its own marker. The row stops the guest
through QEMU's gdbstub (HMP `gdbserver` on `<qmp socket>.fault.gdb`), sets
its PC to `0xE0000000` and detaches. QEMU makes that region execute-never
(`target/arm/ptw.c`, `m_is_system_region`), so the next fetch faults. SYS_INFO
then reads `PANIC`, and `POWER_ON` after the next QMP reset. A trial image that
faults is rolled back at that reset, not at the watchdog's bite.

Before it resets, `tfw_cm_fault` keeps the faulting frame
(`src/hal/cortex-m/hal_fault_frame.h`). Its entry is a naked stub
that picks MSP or PSP by EXC_RETURN bit 2. The record copies the stacked
return address, LR and xPSR from the basic frame (ARMv7-M ARM DDI 0403E,
B1.5.6; the same frame in ARMv8-M, DDI 0553) into three words at
`RAM_END - 127`. Both images place that section there from the same
`mk/arch/cortex-m.mk` line, and the reset does not clear it. A stack pointer
whose frame would leave the image's SRAM is not read, and all three words
then say `0xFFFFFFFF`. The fault row reads the record through the gdbstub
after the reset and requires the PC to be `0xE0000000`.
`test/unit/test_cm_fault_frame.c` pins the save on the host.

The reset path is R18: `test/unit/test_cm_reset_cause.c`
`test_the_markers_are_the_words_the_images_write` and `TestQEMUResetCause`
hold it. The fault record is R19: `test/unit/test_cm_fault_frame.c`
`test_the_record_keeps_pc_lr_and_xpsr` and `TestQEMUFaultPanic` hold it. The
MPU boots are in [MPU guards on the M7](#mpu-guards-on-the-m7).

### The suite rows per board

Every suite row on each board. **Runs** means the row exercises the command.
**Left out** means the board's image cannot serve the row: CAPS lacks bit N,
or the image lacks what CAPS cannot report (a stager, OTA_INFO, an
application). Such a row fails, naming what is missing and the board, rather
than passing having tested nothing (#7), so `qemu_wire_test.sh` leaves it out
of the board's run by name. Both boards boot the same tier, and their CAPS
differ in two bits: the mps2-an505 names `ALIAS_CERT` in its profile, so its
image links the alias certificate (bit 13) and `ATTEST_CSR` (bit 15) beside
the security-event record it keeps (#283).

| Row (`TestFirmware…`) | mps2-an505 (0x40) | mps2-an500 (0x42) |
|---|---|---|
| `Ping`, `PingDeliversTheBootEventWithNoBootWait`, `PingAfterAMalformedBurst`, `Caps`, `Sys`, `Pin`, `Write`, `Timer` | runs | runs |
| `Analog` | left out: CAPS lacks bit 2 (Analog) | left out: CAPS lacks bit 2 (Analog) |
| `PWM` | left out: CAPS lacks bit 3 (PWM) | left out: CAPS lacks bit 3 (PWM) |
| `EEPROM` | runs (bit 6, EEPROM): the platform window, a write and read-back past tfw-boot's span | runs (bit 6, EEPROM) |
| `I2C`, `I2CConfig` | left out: CAPS lacks bit 7 (I2C) | left out: CAPS lacks bit 7 (I2C) |
| `SPIConfig`, `SPILoopback` | left out: CAPS lacks bit 8 (SPI) | left out: CAPS lacks bit 8 (SPI) |
| `OneWire`, `PulseIn` | left out: CAPS lacks bits 9 (OneWire) and 5 (Pulse) | left out: CAPS lacks bits 9 (OneWire) and 5 (Pulse) |
| `AttestRefusedUnprovisioned` | runs, on `boot-unprovisioned.bin` | runs, on `boot-unprovisioned.bin` |
| `AttestEvidenceFrame`, `EvidenceFrameRejectsTamperingAndOtherKeys` | runs (bit 10, Attest) | runs (bit 10, Attest) |
| `SoftwareTierStillCannotIssueACertificate` | runs, on `boot-unprovisioned.bin`: `ERR_NOT_PROVISIONED` | runs: `ERR_UNKNOWN_CMD` |
| `AttestCertIsDICEEvidenceBoundToTheCallersNonce`, `AttestCertWithoutAnApplicationCarriesTheFirmwareMeasurement`, `AttestCertSignatureVerifiesUnderTheDeviceIDKey`, `AttestCertSignatureRejectsTamperingAndOtherKeys`, `AttestCertDiffersWithTheNonce`, `EvidenceAndCertificateShareOneKey` | runs (bit 13, AliasCert) | left out: CAPS lacks bit 13 (AliasCert) |
| `AliasCarriesTheRecordDigest` | runs: the certificate's claims set names the record `HSM_RECORD_READ` answers, before and after a reported signal; again on the version-3 image | left out: CAPS lacks bit 13 (AliasCert), and it keeps no record |
| `ElementReportsItsRootOfTrust`, `BlankElementRefusesToAttest` | left out: not an element | left out: CAPS lacks bit 13 (AliasCert) |
| `AuthSessionIsAdvertisedByTheElementTier`, `AnOperatorSignatureOpensTheSession`, `ASignatureFromAnotherKeyDoesNotOpenTheSession`, `ASignatureBoundToAnotherDevicesSerialIsRefused`, `EachAuthTakesAFreshChallenge` | left out: CAPS lacks bit 14 (AuthSession) | left out: CAPS lacks bit 14 (AuthSession) |
| `AttestCSRPrintsTheSignatureAsHex`, `AttestCSRRefusesBWithNoCertificateMintedForIt`, `CapsNamesAttestCSROnADeviceThatOffersIt` | runs (bit 15, AttestCSR) | left out: CAPS lacks bit 15 (AttestCSR) |
| `AttestCSRSignatureVerifiesOverTheKnownDigest`, `AttestCSRSignatureIsOverTheNonce` | left out: this run computes no CSR digest (`TFW_HW_CRI_DIGEST`) | left out: CAPS lacks bit 15 (AttestCSR) |
| `AttestCSRReportsADeviceThatCannotIssueOne` | runs, on `boot-unprovisioned.bin`: `ERR_NOT_PROVISIONED` | runs (tfwctl refuses on CAPS) |
| `ElementWithoutTheCapsBitIsRefusedAsUnsupported` | runs (tfwctl refuses on CAPS) | runs (tfwctl refuses on CAPS) |
| `OTAAuthLetsTheCommandPastTheGate`, `OTAInfo` | base image: left out, no stager (OTA_STATUS `ERR_UNKNOWN_CMD`) | the same |
| `OTAActivate`, `OTAConfirm` | base image: left out: CAPS lacks bit 14 (AuthSession), and no stager | the same |
| `AppReportsItsApplication` | left out: no application (APP_INFO `ERR_UNKNOWN_CMD`) | left out: same |
| `AppIsAnUnknownCommandWithoutAnApplication` | runs | runs |
| `Refuses{Analog,PWM,Pulse,I2C,SPI,OneWire,TheAuthSession}ItsCapsLacks` | runs: each family's command `ERR_UNKNOWN_CMD` | runs |
| `RefusesAttestCSRItsCapsLacks` | left out: CAPS has bit 15 (AttestCSR) | runs: `ERR_UNKNOWN_CMD` |
| `SoftTierOTAActivateWithoutOTAAuthIsAuthRequired` | staging image: runs (`ERR_AUTH_REQUIRED`) | the same |

**The staging image's OTA rows.** On both boards the wire run boots a
second image: the application built with `OTA_STAGE=1`, under tfw-boot's
store row (`p256-soft:0:1`). That boot runs the firmware, refusal, OTA and app rows.
The firmware and app rows match the table above. The OTA rows differ:

| Row (`TestFirmware…`) | mps2-an505 (0x40) | mps2-an500 (0x42) |
|---|---|---|
| `OTAAuthLetsTheCommandPastTheGate` | runs: stages under the CAPS board id; OTA_CONFIRM is `ERR_UNKNOWN_CMD`; OTA_ACTIVATE gets past the gate | the same |
| `OTAInfo` | left out: single slot, no `BOOT_AB` (OTA_INFO `ERR_UNKNOWN_CMD`) | the same |
| `OTAActivate` | left out: CAPS lacks bit 14 (AuthSession) | the same |
| `OTAConfirm` | left out: CAPS lacks bit 14 (AuthSession) | the same |

### The OTA cycle

A third boot, on a QEMU of its own, runs
`TestQEMUOTACycle` (`sdk/go/cmd/tfwctl/ota_cycle_qemu_test.go`, build tag
`qemu`, `make cortex-m-qemu-cycle`). `cm_image` signs the base application
as the image to stage: `staged.bin`, whole pages with a version-2 trailer for
the board, and `activate.sig`, the ES256 activate authorization over its
measurement. The row:

1. checks that ATTEST's evidence does not already carry `staged.bin`'s
   measurement;
2. stages `staged.bin`, and checks that OTA_STATUS reports it complete;
3. checks that OTA_INFO is refused as `ERR_UNKNOWN_CMD`;
4. sends OTA_AUTH with `activate.sig` and OTA_ACTIVATE for the next reset;
5. checks that OTA_CONFIRM is refused as `ERR_UNKNOWN_CMD`;
6. resets through QMP. In the boot that follows, before any further reset,
   it checks that ATTEST's evidence carries `staged.bin`'s measurement, and
   that OTA_STATUS is `ERR_UNKNOWN_CMD`, because the installed image has no
   stager.

Every wait is the peer seam's and is bounded. The script's trap kills QEMU.

### Why some OTA rows are refused

CAPS has no bit for the stager, for
OTA_INFO or OTA_CONFIRM, or for an application. Each OTA row therefore asks
OTA_STATUS first, which reads and changes nothing. When a board answers
`ERR_UNKNOWN_CMD`, the row checks that the board refuses every OTA command
(0x68 to 0x6F) the same way. A stager without OTA_INFO must also refuse
OTA_CONFIRM as unknown. `AppReportsItsApplication` checks APP_INFO's refusal
in the same way. A simulator always stages, has both commands and links its
application, so on tfwsim the rows run in full. The reasons are:

- **Application stager.** Both profiles name a store (`OTA_STORE := mem`,
  [above](#the-image-store)), so `OTA_STAGE=1` links `ota_stage.c`,
  `ota_prev.c` and OTA_ACTIVATE. The base image is built without it.
  OTA_INFO and OTA_CONFIRM (`ota_ctl.c`, decision 8 of
  [`../ota/adr-ota-image-format-and-trust.md`](../ota/adr-ota-image-format-and-trust.md)) are linked only
  where tfw-boot runs the trial over two slots (`BOOT_AB`). The single-slot
  build of each MPS2 profile, which these rows run, answers those two
  `ERR_UNKNOWN_CMD`. The two-slot build (`BOOT_AB=1`,
  [above](#two-slots)) links them.
- **The soft tier's gate.** It is open (`src/core/auth_session_none.c`), so
  OTA_ACTIVATE with any OTA_AUTH reaches the stager. The authorization is
  checked by tfw-boot at the next reset. One with the wrong key is refused,
  and tfw-boot forgets the mark (`boot/boot_stage.c`). An activate left by
  `OTAAuthLetsTheCommandPastTheGate` therefore installs nothing.
- **tfw-boot's rows.** `mk/boot.mk` adds `mps2-an505` with OTA in boot
  (`…:1:0`, single slot) and a store row on each board (`…:0:1`, whose
  `boot_prev.c` copies the staged image in and PREV back), and an A/B row
  on each (`…:0:1:ab`, [above](#two-slots)). The soft tier
  verifies P-256 on every row. `mk/boot.mk` records no measured size for the
  OTA, store or A/B rows.
- **The reset.** QEMU writes the loaded images back into the code regions on
  every `system_reset`, before the core runs. After a reset the slot holds
  the factory image again. tfw-boot finds the mark, which is still in the
  store, and copies the staged image over the factory image. A successful
  copy leaves the mark in place: tfw-boot forgets it only for a refused
  authorization or a failed install (`boot/boot_stage.c`,
  `boot/boot_main.c`). A later reset therefore starts again from the
  reloaded factory image, and what it installs depends on tfw-boot's checks
  at that point. The cycle row claims only the boot that the image was
  activated into.

## Standards

The port implements Arm's architecture and calling convention and designs
nothing in their place. Both are in [`../reference/README.md`](../reference/README.md):
the AAPCS copied (`aapcs32-2025Q4.rst`), the Armv8-M manual listed under
"Cortex-M sources", as Arm's licence allows:

- *Armv8-M Architecture Reference Manual* (Arm DDI 0553): the vector table,
  VTOR, AIRCR, SysTick, NVIC, PRIMASK.
- *Procedure Call Standard for the Arm Architecture* (AAPCS, Arm IHI 0042):
  the 8-byte stack alignment at a call, the soft-float ABI.

The core follows the Armv8-M Architecture Reference Manual (DDI 0553) and the
AAPCS (IHI 0042), whose 8-byte stack alignment at a public interface sets the
stack top in `mk/arch/cortex-m.mk`. The interrupt numbers are NVIC lines, the
core's IRQ[n] (AN505, DAI 0505, Table 7-1): UART0 on 32 and 33 on mps2-an505,
0 and 1 on mps2-an500 (each `board_profile.h`). They are listed in
[`../reference/README.md`](../reference/README.md).

The peripherals are as QEMU models them (`hw/arm/mps2-tz.c`, `hw/arm/mps2.c`,
`hw/arm/armsse.c`, cited in the boards' `profile.mk`).

## The second board (#17)

`boards/nrf54l15-dk`, board id `0x45`: the nRF54L15's Secure
state on the generic port, application only, soft tier. The SoC is
`src/hal/cortex-m/nrf54l/` with the linker script
`mk/arch/cortex-m/nrf54l.ld`: the vendor's reset-time setup, the 128 MHz
clock, WDT30 and the console on UARTE20 (P1.4/P1.5, the console of Zephyr's
board files for the DK). `firmware-matrix` builds it, and CI's image job builds it
again in the toolchain image. The application is linked at `0x8000` behind
tfw-boot's row `nrf54l15-dk:soft:soft:p256-soft:0:0`.
[`../boards/nrf54l15-dk.md`](../boards/nrf54l15-dk.md) lists what is left.

## The FRDM-MCXN947 (SPEC row `mcxn947`)

`boards/frdm-mcxn947` is NXP's MCXN947, a Cortex-M33, as data, with its SoC
half in `src/hal/cortex-m/mcxn94x/`: the FRO12M clock, the pin banks, WWDT0,
the LPUART4 byte link on LP_FLEXCOMM4 and the RGPIO pins. It has the soft and
enclave tiers,
board id `0x46` (allocated in
[`board-id-registry.md`](../boards/board-id-registry.md)). The application builds
(`make firmware BOARD=frdm-mcxn947`, `CRYPTO=soft` or `CRYPTO=enclave`), in
`firmware-matrix` and in
a CI step per tier. tfw-boot builds for it too, as the row
`frdm-mcxn947:soft:soft:p256-soft:0:0` in `bootloader-check` (and
`frdm-mcxn947:enclave:soft:p256-soft:0:0`, the CDI in the ELS): P-256 verify, a
polled LPUART4 and a flash writer through the boot ROM's flash driver in
`boot/hal/cortex-m/mcxn94x/`. Both rows fit the 32 KB region: flash 8316
(soft) and 8308 (enclave) of 32768 bytes, RAM 8596 of 319488 bytes
([board page](../boards/frdm-mcxn947.md)).
pyOCD writes either image (below). QEMU models no MCX part, so no test runs
either image. The host tests cover the board table
(`board-sweep`), the LPUART's baud arithmetic (`test_mcxn_lpuart`), and the
boot's LPUART and flash writer against a register model and a ROM model
(`test_mcxn_uart`, `test_mcxn_flash`, in `boot-test`). The board page, with its sources and every value still to
confirm against the reference manual, is
[`../boards/frdm-mcxn947.md`](../boards/frdm-mcxn947.md).

## Bench boards

The Cortex-M boards on the bench have profile pages, with vendor citations.
The STM32H573I-DK ([`stm32h573i-dk.md`](../boards/stm32h573i-dk.md)) is a
board of this port: `boards/stm32h573i-dk/` on the `stm32h5` SoC, board
id `0x43`, built in CI (#14). So are the NUCLEO-H563ZI
(`boards/nucleo-h563zi/`, `stm32h5`, `0x47`), the
Pico 2 W ([`rp2350-pico2w.md`](../boards/rp2350-pico2w.md), `rp2350`, `0x44`)
and the nRF54L15 DK ([`nrf54l15-dk.md`](../boards/nrf54l15-dk.md), `nrf54l`,
`0x45`, #17). The
vendor documents the ADRs cite are listed in
[`../reference/README.md`](../reference/README.md), "Cortex-M sources".

## Writing a silicon board: record first

Each silicon board names one debug-probe tool in its `profile.mk`
(`CM_FLASH_TOOL`, with `CM_PROBE_TARGET` and the flash base), and
`mk/arch/cortex-m.mk` holds the recipes.

| Board | Tool | Reads besides the flash |
|---|---|---|
| `stm32h573i-dk` | STM32CubeProgrammer CLI, `STM32_Programmer_CLI` (ST UM2237) over the on-board STLINK-V3EC | option bytes, displayed (`-ob displ`); with `CM_FLASH_TOOL=pyocd` and target `stm32h573iitx`, the option-byte registers read-only into the record's `.extra.txt` as `NAME : 0xVALUE` lines, `TZEN` and `PRODUCT_STATE` among them, the form `make tfm-flash` reads. `make lock-check`, with pyOCD only: `DBGMCU_SR`, the unique id, `WRP1R_CUR` and `HDP1R_CUR`, into the signed lock record `<board>-<serial>-lock.txt` |
| `nucleo-h563zi` | `STM32_Programmer_CLI`, as on the STM32H573I-DK; no pyOCD option-byte path in its profile | option bytes, displayed (`-ob displ`) |
| `rp2350-pico2w` | `picotool` 2.0.0 or later, the board in BOOTSEL | OTP, dumped (`otp dump`) |
| `nrf54l15-dk` | SEGGER J-Link Commander, `JLinkExe`, over the DK's on-board J-Link, device `NRF54L15_M33` | UICR, 4 KB at `0x00FFD000` (the address is still to confirm) |
| `frdm-mcxn947` | `pyocd` with the `mcxn947vdf` pack, over the on-board MCU-Link | none yet: the protected-flash region is not cited |

The order on the bench is always the same, with the probe's serial number
given on the command line and never written into the repository:

1. `make board-record BOARD=<board> CM_PROBE_SERIAL=<serial>` reads the whole
   flash to `build/records/<board>-<serial>-<UTC time>.flash.bin`, with the
   extra read beside it and a `.sha256`. A read shorter than the board's flash
   is kept as `.short` and fails. `make clean` keeps `build/records/`; copy the
   records to the bench host's record directory as well.
2. `make flash` and `make boot-flash`, with the same `BOARD` and
   `CM_PROBE_SERIAL`, refuse to write while no whole record of that board and
   probe exists. Each converts the image to binary, writes it and reads it back
   to compare. `make boot-flash` refuses an image that leaves the boot region.
   On `stm32h573i-dk`, `nucleo-h563zi`, `frdm-mcxn947` and `rp2350-pico2w`, `make
   bench-flash` writes the signed set `make cortex-m-dk-image` packed, under the same checks:
   `bench.hex`, or the HEX `BENCH_FLASH_HEX` names. It reads the HEX once and
   splits it into its boot, application and platform block, each held to its
   region (the boot region, the slot, the platform block's one sector, from
   the board's profile), and refuses, writing nothing, a HEX that lacks a
   part, has a part off its region's base or a record outside the three
   regions. Each part is written and read back on its own; no byte between
   them is sent, so the user EEPROM is left as it was.
3. `make board-restore BOARD=<board> CM_PROBE_SERIAL=<serial>
   BOARD_RESTORE_IMAGE=build/records/<record>.flash.bin` checks the record's
   length and hash, writes it at the flash base and reads it back to compare.

`make lock-check BOARD=stm32h573i-dk` writes nothing to the board and needs no
factory record. Its lock record is a second file in the same directory, one for
each board and probe, and each run that finds the debug port open replaces it:
[`../security/fuses-and-lockbits.md`](../security/fuses-and-lockbits.md#the-stm32h573s-lock-check).
It refuses every `CM_PROBE_ARGS` but `-f <rate>`. The other boards have no lock
check.

The recipes never erase or write option bytes, never change protection, a
lock or RDP, and never write OTP or a fuse. `CM_PROBE_ARGS` or
`CM_PROBE_TARGET` words that name such an operation are refused, and so is a
serial that is not letters, digits, `-` or `_`. A missing tool fails with its
name and how to install it. `mps2-an505` keeps its refusals: QEMU is not
written. `scripts/test_cortex_m_flash.py` (`make scripts-test`) pins the
`make -n` lines and runs each cycle against a fake tool on `PATH`
(`test_write_without_record_is_refused`, `test_restore_needs_a_record`,
`test_no_refused_operation_in_any_line`, `test_refused_probe_args`); the
restore recipe is `mk/board-restore.mk`. These are R14 and R15.

## Open questions for the owner

From #161 and the reference-part ADR's open questions. Each is open; the code
takes the reversible option.

1. **Soft-float ABI.** Every image builds `-mfloat-abi=soft`
   (`mk/arch/cortex-m.mk`). It costs one flag to change. Does it stand for the
   Cortex-M7 and Cortex-M33 parts with an FPU?
