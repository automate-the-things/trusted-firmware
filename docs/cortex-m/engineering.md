# Cortex-M — engineering

> **Status: DRAFT** · Scope: trusted-firmware · Issue: #161, audit #458 · Last verified: 2026-11-16

## Files

| File | Role |
|---|---|
| `mk/arch/cortex-m.mk` | The architecture: toolchain check, flags, RAM count, placement symbols, the flash refusal |
| `mk/arch/cortex-m-targets.mk` | `integration-test-cortex-m`, `integration-test-cortex-m-wire` and their QEMU runs; read on every invocation, so the tests need no `BOARD` |
| `mk/arch/cortex-m/image.ld` | The linker script for both images and both MPS2 boards (and every SoC without its own); every address comes in as a symbol |
| `src/hal/cortex-m/cm_regs.h` | The core registers the port uses (VTOR, AIRCR, SysTick, NVIC) and the `tfw_cm_*` barrier and interrupt-mask helpers |
| `src/hal/cortex-m/hal_early.c`, `hal_early.h` | The vector table, the C reset handler and the fault handler both images link; the reset marker |
| `src/hal/cortex-m/hal_reset_decode.h`, `hal_fault_frame.h` | The marker's decode to a reset cause; the fault record's layout |
| `src/hal/cortex-m/hal_sys.c`, `hal_tick.c`, `hal_nvm.c`, `hal_handoff.c`, `hal_eeprom.c` | The core half of `include/tfw/hal.h`; `hal_eeprom.c` only with the stager |
| `src/hal/cortex-m/hal_types.h` | The architecture's HAL types |
| `src/hal/cortex-m/mps2/` | The SoC: `hal_uart.c`, `hal_gpio.c`, `hal_adc.c`, `hal_soc.c` (watchdog), `hal_bus.c` over `sbcon.c` (I2C) and `pl022.c` (SPI), `soc_regs.h` |
| `boot/hal/cortex-m/boot_hal_cortex-m.c` | tfw-boot's core half of `boot/boot_hal.h` |
| `boot/hal/cortex-m/boot_ota_store_cortex-m.c` | The store rows' memory image store |
| `boot/hal/cortex-m/boot_factory.c`, `boot_factory_none.c` | The two-slot rows' factory copy; empty on one slot |
| `boot/hal/cortex-m/recovery_halt.c` | The refusal on a row without OTA in boot: halt, naming the reason in an EVENT frame (#542) |
| `boot/hal/cortex-m/mps2/boot_uart.c` | tfw-boot's polled UART |
| `boards/mps2-an505/`, `boards/mps2-an500/` | `profile.mk` (map, budgets, tiers, rows), `board_profile.h` (id, features, regions), `board.c` (pin table) |
| `test/integration/cortex-m/cm_image.c` | The signer and jig: provisions tfw-boot, signs the application three ways, writes the platform block and, per row, the staged images |
| `test/integration/cortex-m/qemu_test.sh` | The three QEMU runs |
| `test/integration/cortex-m/qemu_wire_test.sh`, `qmp_pty.py`, `qmp_regs.py` | The wire suite's runs over a pty and QMP |
| `test/unit/test_board_mps2-an505.c`, `test_board_mps2-an500.c` | The pin tables on the host |
| `test/unit/test_mps2_bus.c`, `test_mps2_spi_row.c` | The bus driver over a simulated SBCon; the SPI=1 row's bus table |

## Requirements

Audited 2026-11-16 (#458) against SPEC row `cortex-m` (`docs/SPEC.md`) and
this page's invariants. Status is the code on main; a test is a file and the
test in it, or the make target that runs it. R1–R16 are the SPEC row's
text, R17–R24 this page's.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| R1 | A generic Cortex-M port, not tied to a board: a HAL and a boot-HAL port | done (QEMU) | `src/hal/cortex-m/hal_early.c`, `hal_sys.c`; `boot/hal/cortex-m/boot_hal_cortex-m.c` | `test/integration/cortex-m/qemu_test.sh` (`make integration-test-cortex-m`) |
| R2 | Cortex-M33 first: `mps2-an505`, board `0x40`, soft tier | done (QEMU) | `boards/mps2-an505/` | `test/unit/test_board_mps2-an505.c` `test_the_board_is_the_provisional_cortex_m_id` |
| R3 | Cortex-M7 first: `mps2-an500`, board `0x42`, sharing the MPS2 drivers and linker script | done (QEMU) | `boards/mps2-an500/`, `src/hal/cortex-m/mps2/`, `mk/arch/cortex-m/image.ld` | `test/unit/test_board_mps2-an500.c` `test_the_board_is_the_cortex_m7_qemu_id` |
| R4 | Boards are data, held in board profiles | done | `boards/<board>/profile.mk`, `board_profile.h`, `board.c` | `test/unit/test_board_mps2-an505.c` `test_a_pin_beyond_the_board_is_refused` (`make board-sweep`) |
| R5 | Per-architecture code only behind the HAL, the boot HAL and the board profiles | done: the leak gate holds, and cppcheck analyses the Cortex-M HAL and boot HAL once per Cortex-M board with that board's header (slice 3) | `mk/host.mk` `lint-arch-leak` (`ARCH_LEAK_CM_PAT`), `lint` (`LINT_ARCH_RUNS`) | `make lint-arch-leak-selftest`; `make lint` (prints `cppcheck cortex-m:<board>:<soc> clean` per run) |
| R6 | ADR for the reference part and CI emulation target (#14) | done: accepted, ruling 632 item 208 a | `docs/cortex-m/adr-reference-part-and-emulation.md` | none: a decision record |
| R7 | ADR for the trust model and TF-M (#15) | done: accepted, ruling 632 item 208 a; its open questions 2–13 stay open | `docs/cortex-m/adr-trust-model-vs-tf-m.md` | none: a decision record |
| R8 | The reference part is the i.MX 95 M7 (row `imx95`) | partial: board and SoC built and host-tested, not run on silicon (slice 5) | `boards/frdm-imx95-m7/`, `src/hal/cortex-m/imx95/` | `test/unit/test_board_frdm-imx95-m7.c` `test_the_board_is_the_next_provisional_cortex_m_id` |
| R9 | The second target is the STM32H5 (row `stm32h5`) | partial: board, SoC and boot flash driver built and host-tested; the STM32H573I-DK ran console, `CAPS` and tfw-boot's verify and boot on 2026-11-17 (#535, `docs/boards/stm32h573i-dk.md` "Bench run"); the TF-M secure world is built in CI and not run (slice 2); the NUCLEO-H563ZI has not run (slice 5) | `boards/stm32h573i-dk/`, `src/hal/cortex-m/stm32h5/`, `boot/hal/cortex-m/stm32h5/` | `test/unit/test_board_stm32h573i-dk.c` `test_the_board_is_its_registered_id`; `test/unit/boot/test_boot_stm32h5_flash.c` |
| R10 | Until hardware arrives, the targets are emulated in QEMU for CI; CI's image job runs `make integration-test-cortex-m` | done | `mk/arch/cortex-m-targets.mk`; `.github/workflows/ci.yml` step "make integration-test-cortex-m (toolchain image)" | `test/integration/cortex-m/qemu_test.sh` |
| R11 | tfw-boot verifies a P-256 signature in software and boots the firmware, which answers `CAPS` across a reset; a tampered image and one signed with another key are refused | done | `boot/hal/cortex-m/boot_hal_cortex-m.c`, `boot/verify/p256_key_slot.c`; signer `test/integration/cortex-m/cm_image.c` | `test/integration/cortex-m/qemu_test.sh` |
| R12 | Both MPS2 boards build with two slots (`BOOT_AB=1`), swap-move, slots and platform block in memory QEMU's reset does not reload, a tfw-boot A/B row per board | done | `boot/hal/cortex-m/boot_slots.h`, `boot/hal/cortex-m/mps2/boot_flash.c`, `boards/mps2-an50*/profile.mk` | `test/unit/boot/test_boot_slots_mps2.c` `test_no_two_regions_overlap` |
| R13 | `make integration-test-cortex-m-wire` runs five Go tests on both boards: OTA_INFO on both slots, a confirmed update kept, an unconfirmed one rolled back, an image below the floor refused, a trial ended by the watchdog and rolled back | done | `test/integration/cortex-m/qemu_wire_test.sh`; `.github/workflows/ci.yml` | `sdk/go/cmd/tfwctl/ota_ab_qemu_test.go` `TestQEMUABInfo`, `TestQEMUABConfirm`, `TestQEMUABRollback`, `TestQEMUABFloor`, `TestQEMUABWatchdog` |
| R14 | The four silicon boards are written through one probe tool each; `make board-record` first, `make flash` and `make boot-flash` refuse without the record, `make board-restore` writes it back | done (tooling) | `mk/arch/cortex-m.mk` (`CM_TOOL_*`, `cm_read_*`, `cm_write_*`), `mk/board-restore.mk` | `scripts/test_cortex_m_flash.py` `test_write_without_record_is_refused`, `test_restore_needs_a_record` (`make scripts-test`) |
| R15 | No option-byte, protection, lock, OTP or fuse operation is ever run | done | `mk/arch/cortex-m.mk` (`CM_PROBE_ARGS` refusal) | `scripts/test_cortex_m_flash.py` `test_no_refused_operation_in_any_line`, `test_refused_probe_args` |
| R16 | Then hardware, in the order SE052F, i.MX 95 M7, STM32H5 | not started: no Cortex-M board has been written (slice 5) | — | none yet: needs the boards |
| R17 | No `#if` outside the four places | done | every Cortex-M file selected by `ARCH` and `SOC` in `mk/` | `make lint-conditionals` (`mk/host.mk`) |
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
`test_a_deeper_stack_leaves_less_free_ram` (slice 4), as the AVR and ESP32
halves are by `test/unit/hal/test_avr_sys_mutate.c` and
`test/unit/test_esp_sys_mutate.c`.

## Remaining slices

1. **MPU-only isolation on the M7**: Done (#482; ruling 632 item 208 a,
   #15 option (c); it also answers open question 2 below).
   `src/hal/cortex-m/hal_mpu.c` arms three no-access, execute-never PMSAv7
   regions from `tfw_cm_reset` (`hal_early.c`) on `mps2-an500`
   (`TFW_CM_MPU` in its `board_profile.h`): a 32-byte null guard at 0, a
   2 KiB stack guard at the stack floor (`__heap_start`), and tfw-boot's
   region, hidden from the application; tfw-boot disarms its own table in
   `tfw_boot_jump_application` (`boot/hal/cortex-m/boot_hal_cortex-m.c`).
   A violation escalates to HardFault and ends in `PANIC`. The guard holds
   because every Cortex-M build refuses a frame over 1024 bytes, a VLA and
   `alloca` (`mk/arch/cortex-m.mk` `CM_FRAME_CFLAGS`, on the LTO link too), so
   no frame steps over it (the largest LTO-link frame today is tfw-boot's
   `boot_policy.c`, 744 bytes); `make cm-frame-bound-check`, run by
   `bootloader-check`, proves the refusal. Tests:
   `test/unit/test_cm_mpu.c` (`make host-test`) on the region table, and
   `TestQEMUMPUNullRead` (`sdk/go/cmd/tfwctl/mpu_qemu_test.go`), the
   `mpu` cycle of `make integration-test-cortex-m-wire` on `mps2-an500`.
   No hardware.
2. **TF-M on the M33** (#15 option (b1) and follow-up F1; #608): the secure
   world is TF-M v2.3.1 Profile Medium with BL2 (MCUboot) and our DICE layer
   as an Application RoT partition (`src/tz/tfm`, built by `make tfm-secure
   BOARD=stm32h573i-dk`). `scripts/tfm-measure.sh` measures it on the
   STM32H573I-DK: two secure trees, both without TF-M's Initial Attestation
   (the DICE build turns it off), one with the partition; the partition is
   the secure image's growth and, separately, its own input sections in
   `tfm_s.map` (`libtfm_app_rot_partition_tfw_dice.a`). `make scripts-test`
   runs `scripts/test_tfm_measure.py` over a fixture map.

   | Partition | flash | RAM | Source |
   |---|---|---|---|
   | tf-m-extras' example partition (the stub, one IPC service) | 580 B | 576 B | the script before #608 slice 8, ADR #15's F1 table (#483) |
   | our DICE partition | 3536 B (3.4 KiB) | 4151 B (4.0 KiB) | the link map (`libtfm_app_rot_partition_tfw_dice.a` in `tfm_s.map`), from `scripts/tfm-measure.sh` in CI run 47879440671 (tfm-secure job): TF-M TF-Mv2.3.1 (0b40d7806136), `stm/stm32h573i_dk`, `profile_medium`, BL2 on, Initial Attestation off, MinSizeRel, arm-none-eabi-gcc 14.2.1 20241119, CMake 3.31.6 |

   The two figures for the partition differ in what they count. The link map
   counts our archive only: 3536 B of flash and 4151 B of RAM. The difference
   between the secure image with the partition (86012 B flash, 48824 B RAM)
   and without it (82340 B flash, 44632 B RAM) also counts the partition's
   manifest, the SPM's tables for it and alignment: 3672 B (3.5 KiB) of flash
   and 4192 B (4.0 KiB) of RAM. In the same run BL2 (MCUboot) is 49220 B
   (48.0 KiB) of flash and 26168 B (25.5 KiB) of RAM, and BL2 with the secure
   image with the partition 135232 B (132.0 KiB) and 74992 B (73.2 KiB).

   The stub had no crypto and no builders; ours links the DICE core, the
   template walker, the UCCS encoder and the PSA Crypto provider, and at
   3.5 KiB of flash by either figure it comes in under the plan's estimate
   (4 to 6 KB).
   The STM32H573I-DK secure image those figures measure keeps TF-M's own
   crypto configuration: #608 slice 9a changes the QEMU smoke's build only
   (below).
   The row #590 `TZ=1` image (`src/hal/cortex-m/tz/`) is not this secure
   world: it is kept, frozen, as the SAU and NSC fixture QEMU mps2-an505 runs
   (`make integration-test-cortex-m-tz`), since TF-M has no platform for that
   machine (ADR #15 open question 11). On the TF-M boards tfw-boot has no row:
   "none; BL2 is MCUboot" (ADR #15 F4).
   Built in CI and never run on the board: the bench run is
   `docs/boards/stm32h573i-dk.md`, "TF-M bench run (slice 9)", the onboarding
   ADR's remaining slice 6 (`docs/multi-arch/adr-stm32h573i-dk-onboarding.md`).
   Owner ruling 1881 (2026-12-09) allows TZEN and the secure watermark to be
   set and regressed on the dev board; nothing permanent.

   Q4 (ADR #15 open question 11; #608 slice 9a): TF-M's own `arm/mps2/an521`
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
   through `psa_call` and passes only on `tfw-dice-smoke: PASS`, the key
   matching the one `make tfm-smoke-expected` derives on the host from the
   same development inputs. CI's tfm-secure job runs the smoke; its result
   is Q4's answer, and this page gives none before that job has passed.
   profile_medium has no deterministic ECDSA (its P-256 signing is p256-m's
   randomized one), which the partition signs with, so without it `ATTEST`
   answers `TFW_ERR_CRYPTO`. For every platform, `scripts/tfm-build.sh`
   passes `-DTFM_TF_PSA_CRYPTO_PLATFORM_EXTRA_CONFIG_PATH` with
   `src/tz/tfm/crypto_extra_config.h` (`PSA_WANT_ALG_DETERMINISTIC_ECDSA`). TF-M v2.3.1 declares the variable empty
   in `config/config_base.cmake:198` and reads it in
   `secure_fw/partitions/crypto/CMakeLists.txt:129`, which turns it into
   `TF_PSA_CRYPTO_USER_CONFIG_FILE` for TF-PSA-Crypto; the platform's
   `platform/ext/target/arm/mps2/an521/config.cmake` does not set it. Until #1586 the
   STM32H573I-DK build got no extra configuration, so its `ATTEST` under
   TF-M answered `TFW_ERR_CRYPTO`; #1586 passes the same file to its secure
   image, which fixes that in the build. The fixed image has not yet run on
   the board, and its size with the extra configuration is CI's tfm-secure
   job's measure, not this page's.
   `scripts/test_tfm_qemu_run.py` tests the run script with a stub QEMU.

   Our firmware is TF-M's non-secure image on QEMU mps2-an521 (#608 slice 9):
   `make tfm-ns-image BOARD=mps2-an505 TFM_WORK=...` reads the non-secure
   code and data region from the TF-M build in `TFM_WORK`
   (`scripts/tfm-ns-layout.sh`, through the preprocessor with the build's
   `CMakeCache.txt`), links the firmware there with `TFM_NS=1` (the DICE
   partition's client answers the attestation commands), and signs its
   `.bin` with `scripts/tfm-ns-sign.sh`: the build's `api_ns` export's
   `wrapper.py`, layout, non-secure key and `spe_config.cmake` MCUboot
   settings, as slice 9a's smoke image is signed, writing
   `TFM_WORK/tfw-ns/tfw_ns_signed.bin` and printing its SHA-256. The key is
   the build's non-secure development key: never a provisioned one, and none of ours is made. Slice 9a's script boots it as
   `scripts/tfm-qemu-run.sh bl2.axf tfm_s_signed.bin tfw_ns_signed.bin@<NS slot>`.
   With `TFM_NS=1` the image runs Non-secure: its startup stops the
   Non-secure watchdog (0x4008_1000), not the Secure one, and writes no SAU,
   NSACR or Secure-alias SCB register. Decided: NS aliases under
   `TFM_NS=1` (ruling 109). `boards/mps2-an505/board_profile.h` then puts
   TIMER0 at its Non-secure alias 0x4000_0000, the application region at
   TF-M's `NS_CODE_START` (passed in as `TFW_MPS2_TFM_NS_CODE_START`), and
   the platform block (0x281F_F000) and the image store (0x281B_D000,
   264 KiB) at the top of TF-M's Non-secure data, 0x2810_0000 to
   0x281F_FFFF (TF-M an521 `region_defs.h`, `target_cfg.c`); `RAM_END`
   stops below them. The Secure aliases' plain NS twins would still fault:
   0x2800_0000 is TF-M's Secure data and the SRAM3 MPC above 0x2820_0000 is
   left Secure. `test_mps2_map_ns` and `test_mps2_map_s` (`make host-test`)
   pin both maps. `TFM_NS=0` builds as before.

   The wire run (#608 slice 9e): the tfm-secure job's "Wire suite on our
   non-secure image" step builds that image against the an521 tree and runs
   `make integration-test-tfm-wire BOARD=mps2-an505 TFM_WORK=...`, which
   boots BL2, the secure image and ours on one QEMU `mps2-an521`
   (`test/integration/cortex-m/qemu_tfm_wire_test.sh`, the UART on a pty and
   QMP on a socket, as `qemu_wire_test.sh`) and runs `make hw-test` with the
   identity rows only: CAPS, the `ATTEST` evidence frame, `ATTEST_CERT` and
   `ATTEST_CSR`, every signature verified against the development DeviceID
   key `make tfm-smoke-expected` derives on the host (`DEVICEID`). The rows
   it leaves out are named in the script's header with their reasons: the
   soft and element tiers' refusals, the firmware-measurement row (BL2
   measures the image here, not tfw-boot), the CSR digest row (go-xkms's
   certificate profile) and every non-identity row, which the soft image
   runs. `scripts/test_qemu_tfm_wire_args.py` tests the script with a stub
   QEMU. The image store, platform block and application region are in
   TF-M's non-secure memory under `TFM_NS=1`, as above.
3. **cppcheck on the Cortex-M HAL** (#14 follow-up "the lint gates"): done.
   `make lint` already ran it, one run per `LINT_ARCH_RUNS` board with
   `-Isrc/hal/cortex-m` and that board's header; each run now prints its
   name when clean, and a defect planted in `src/hal/cortex-m/` fails it.
4. **`tfw_hal_free_ram` on the host**: done. `test/unit/hal/test_cortexm_sys.c`
   pins `src/hal/cortex-m/hal_sys.c`'s count from `__heap_start` to the
   stack, with its reset cause, reset and watchdog calls; run by
   `make host-test`, and it fails with the subtraction reversed.
5. **Silicon**: the SE052F (row `secure-element-se05x`),
   the i.MX 95 M7 (row `imx95`; trusted-imx95 must first give the M7 its
   logical machine, console and boot-container slot) and the NUCLEO-H563ZI
   (row `stm32h5`), each `make board-record` before any write and its run
   recorded on the board's bench page. Needs hardware and other rows. The
   STM32H573I-DK's first run is done (2026-11-17, #535,
   `docs/boards/stm32h573i-dk.md` "Bench run"); its TF-M run is slice 2's.
6. **Owner decisions**: open questions 1 and 3 below (the first physical
   board's id, soft-float on FPU parts), and #15's F3, the
   `docs/multi-arch/architecture.md` §6 change with the `cortex-m` and
   `stm32h5` SPEC rows; the SPEC status change is the owner's.

## Invariants

- **No `#if` outside the four places.** The port adds none: every Cortex-M
  file is selected by `ARCH` and `SOC` in the make files, and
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
matched against two patterns:

- `ARCH_LEAK_PAT`, the AVR's: `<avr/`, `F_CPU`, `MCUSR`, a bare `PROGMEM`.
  Exempt: `src/hal/avr/`, `boot/hal/avr/`.
- `ARCH_LEAK_CM_PAT`, the Cortex-M's: `cm_regs.h`; CMSIS headers
  (`core_cm*.h`, `cmsis_*.h`); the `tfw_cm_*` helpers; `TFW_CM_REG`,
  `TFW_CM_VTOR`, `TFW_CM_AIRCR*`, `TFW_CM_SYST_*`, `TFW_CM_NVIC_*`; `SCB`,
  `NVIC`, `SysTick*`; `__DSB`, `__ISB`, `__DMB`, `__WFI`, `__WFE`,
  `__disable_irq`, `__enable_irq`; and an asm string beginning `dsb`, `isb`,
  `dmb`, `wfi`, `wfe`, `cpsie`, `cpsid`, `msr` or `mrs`. Exempt:
  `src/hal/cortex-m/`, `boot/hal/cortex-m/`.

`include/tfw/progmem.h` is exempt from both. A board constant such as
`TFW_CM_PLATFORM_BASE` is board data and is not matched. `lint-arch-leak-selftest`
plants each leak in a temporary tree and checks the gate fails on it, and that
prose in a comment and the exempt directories pass.

## `progmem.h` and far reads

`include/tfw/progmem.h` is the one toolchain shim. Off AVR, `TFW_PROGMEM` is
empty and the `tfw_pgm_*` reads are plain dereferences. The far reads,
`tfw_pgm_far_u8` and `tfw_pgm_far_u32`, are `volatile` dereferences. Two
tables tfw-boot holds, the P-256 key slot (`boot/verify/p256_key_slot.c`) and
the UDS (`boot/tier/cdi_soft.c`), are built all `0xFF` and written into the
image after the link. Under `-Os -flto` a plain read of a `const` table with a
visible initialiser folds to the initialiser, so the "erased" check would
become a constant and the provisioned bytes would never be read. AVR's ELPM
never had the problem.

## Tests

| Test | Target | What it pins |
|---|---|---|
| `test/unit/test_board_mps2-an505.c`, `test_board_mps2-an500.c` | `make board-sweep` | each board's id and name; two pins, both LEDs on port 0, bits 0 and 1; no ADC or PWM on any pin; a pin past the table is `TFW_ERR_BAD_PIN` |
| `test/unit/test_mps2_bus.c`, `test_mps2_spi_row.c` | `make host-test` | the I2C driver over a simulated SBCon; the SPI=1 row's bus table |
| `test/integration/cortex-m/qemu_test.sh` | `make integration-test-cortex-m` | genuine image answers `CAPS` across a soft reset; tampered and other-key images stay silent with QEMU still up |
| `test/integration/cortex-m/qemu_wire_test.sh` | `make integration-test-cortex-m-wire` | the tfwctl wire suite and the QEMU rows per board ([README](README.md)) |
| `scripts/test_qemu_wire_args.py` | `make scripts-test` | the modes `qemu_wire_test.sh` accepts |
| `firmware-matrix` | CI | both boards' rows build with every other board |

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

CI runs both boards in the toolchain image, as their own steps:
`make firmware` and `make bootloader` for each board, then
`make integration-test-cortex-m (toolchain image)` and
`make integration-test-cortex-m-wire (toolchain image)`. Neither is in
`make ci`, so a red Cortex-M boot shows as its own step.

## Standards

The port implements Arm's architecture and calling convention and designs
nothing in their place. Both are in [`../reference/README.md`](../reference/README.md):
the AAPCS copied (`aapcs32-2025Q4.rst`), the Armv8-M manual listed under
"Cortex-M sources", as Arm's licence allows:

- *Armv8-M Architecture Reference Manual* (Arm DDI 0553): the vector table,
  VTOR, AIRCR, SysTick, NVIC, PRIMASK.
- *Procedure Call Standard for the Arm Architecture* (AAPCS, Arm IHI 0042):
  the 8-byte stack alignment at a call, the soft-float ABI.

The peripherals are as QEMU models them (`hw/arm/mps2-tz.c`, `hw/arm/mps2.c`,
`hw/arm/armsse.c`, cited in the boards' `profile.mk`).

## Open questions for the owner

From #161 and the reference-part ADR's open questions. Each is open; the code
takes the reversible option.

1. **Board ids.** `0x40` and `0x42` are recorded in
   [`../boards/board-id-registry.md`](../boards/board-id-registry.md), in the
   `0x40`–`0x7F` Cortex-M range. Which id does the first physical Cortex-M
   board take?
2. **MPU guard regions.** The port programs no MPU. Should stack-overflow
   and null-pointer guard regions, and a region that hides tfw-boot from the
   application, be in the next slice or follow the trust-model ADR?
3. **Soft-float ABI.** Every image builds `-mfloat-abi=soft`
   (`mk/arch/cortex-m.mk`). It costs one flag to change. Does it stand for the
   Cortex-M7 and Cortex-M33 parts with an FPU?
