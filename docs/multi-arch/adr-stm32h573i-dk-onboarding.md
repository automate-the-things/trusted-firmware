# ADR: onboarding the STM32H573I-DK

> **Status: NORMATIVE** · Scope: trusted-firmware, documentation only · Last verified: 2026-12-24
> Conflicts with this document are defects. Fix them here first.

Decision status: PROPOSED. Issue: #126. SPEC row: `stm32h5` (in progress).
Related: #14
([`../cortex-m/adr-reference-part-and-emulation.md`](../cortex-m/adr-reference-part-and-emulation.md)),
#15 ([`../cortex-m/adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md)),
board page [`../boards/stm32h573i-dk.md`](../boards/stm32h573i-dk.md).

Each board gets one docs-only onboarding ADR. This is the STM32H573I-DK's.
This ADR changes no code, no `mk/` file, no board profile, no board id and no
wire vector, and it decides nothing the owner has not decided: every choice is
an open question below.

Open questions 1, 2 and 5 and the `stm32h5` row's open decision are closed by
[`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md): the secure world
on this board is upstream TF-M Profile Medium (ADR #15 (b1)) with our DICE
layer, the DeviceID and the alias keys as an Application RoT partition, with
evidence through go-xkms device-attest-01. ST's Secure Manager and a PSA token
verifier are **not taken**. The hardware facts below stand; the passages that
offered the Secure Manager are marked.

## The question

Before any port starts, the project needs a record of:

1. what the board is for here, and which SPEC row it serves;
2. its root of trust, and how that maps onto TCG DICE;
3. where it sits against ADR #14 and ADR #15;
4. how it is brought onto the bench host without harming it;
5. what the owner still has to decide.

## Context

- **No ST document has been read.** Every ST document below is cited by its number and title. Each section is
  marked **to confirm**, and no section number is given that was not read.
  The documents are:
  - RM0481, the STM32H563/H573 reference manual (product state, option bytes,
    TrustZone, HDP, the boot paths);
  - DS14121, the STM32H573xx datasheet;
  - UM3143, *Discovery kit with STM32H573II MCU*;
  - UM3254, *Secure Manager for STM32H573xx microcontrollers* (Rev 8, August
    2025, per the board page);
  - UM3238, *STM32H573xx STM32TrusteeSM security guidance for SESIP 3
    certification*;
  - UM2237, *STM32CubeProgrammer software description* (the manual for
    `STM32_Programmer_CLI`; number to confirm).
- **The TCG DICE texts are not in `docs/reference/`.** Their licence forbids a
  copy, so [`../reference/README.md`](../reference/README.md) lists them by title
  and URL only ("Not redistributable"):
  - *TCG Hardware Requirements for a Device Identifier Composition Engine*,
    Revision 78, whose §5 form (2) is the layer-0 CDI we implement on AVR;
  - *TCG DICE Attestation Architecture*, Revision 23, whose §6.1.4 defines
    `tcg-dice-UCCS-evidence`.
- **What the board is** (board page): an STM32H573II, a Cortex-M33 with
  TrustZone-M, 2 MB of flash and 640 KB of RAM (neither confirmed against
  DS14121), an on-board STLINK-V3EC with a Virtual COM port, and 10/100 Ethernet
  from the MCU's MAC. It is an upstream TF-M platform at v2.3.1 (ADR #15).

## Requirements

One line per requirement of SPEC row `stm32h5` (`docs/SPEC.md`) and of this
ADR, against main. "Test" names a file and a test in it;
`make host-test` runs the C suites and `make scripts-test` the Python ones. A
line with no test has none on main. Nothing below has run on the NUCLEO-H563ZI;
what has run on the STM32H573I-DK is on its board page, sections
[The board](../boards/stm32h573i-dk.md#the-board),
[Hardware crypto on the kit](../boards/stm32h573i-dk.md#hardware-crypto-on-the-kit),
[Bench run](../boards/stm32h573i-dk.md#bench-run) and
[Feature matrix](../boards/stm32h573i-dk.md#feature-matrix).

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| 1 | STM32H573I-DK as data on the generic Cortex-M port, board id 0x43 | done | `boards/stm32h573i-dk/board_profile.h`, `boards/stm32h573i-dk/board.c`, `boards/stm32h573i-dk/profile.mk` | `test/unit/test_board_stm32h573i-dk.c`: `test_the_board_is_its_registered_id` |
| 2 | The `stm32h5` SoC's clock: HSI at 64 MHz, flash wait states | done | `src/hal/cortex-m/stm32h5/hal_soc.c`, `src/hal/cortex-m/stm32h5/h5_calc.h` | `test/unit/test_stm32h5_soc.c`: `test_early_sets_flash_latency_3_for_64mhz`; `test/unit/test_stm32h5_calc.c`: `test_the_hsi_needs_three_wait_states` |
| 3 | The SoC's watchdog (IWDG) | done | `src/hal/cortex-m/stm32h5/hal_soc.c` | `test/unit/test_stm32h5_soc.c`: `test_arm_timeout_is_4_seconds`, `test_pet_writes_the_reload_key_only` |
| 4 | The SoC's GPIO | done | `src/hal/cortex-m/stm32h5/hal_gpio.c` | `test/unit/test_stm32h5_gpio.c`: `test_output_is_moder_01_no_pull_and_push_pull` |
| 5 | The ST-LINK console on USART1 (PA9/PA10) | done | `src/hal/cortex-m/stm32h5/hal_uart.c`, `src/hal/cortex-m/stm32h5/soc_console.h` | `test/unit/test_stm32h5_uart.c`: `test_the_pins_are_pa9_and_pa10_on_af7`, `test_brr_for_115200_at_64mhz` |
| 6 | Reset causes for the boot record | done | `src/hal/cortex-m/stm32h5/soc_reset.c` | `test/unit/test_stm32h5_reset.c`: `test_each_flag_with_a_value_maps_to_it` |
| 7 | Built in CI as `mps2-an505` is, application and tfw-boot | done | `.github/workflows/ci.yml` (steps `make firmware BOARD=stm32h573i-dk`, `make bootloader BOARD=stm32h573i-dk`); `mk/boot.mk` (row `stm32h573i-dk:soft:soft:p256-soft:0:0`) | the CI steps themselves; no QEMU machine models the STM32H5 (`profile.mk`) |
| 8 | tfw-boot programs the flash through a boot-only flash-interface driver, host-tested | done | `boot/hal/cortex-m/stm32h5/h5_flash.c`, `boot/hal/cortex-m/stm32h5/boot_flash.c` | `test/unit/boot/test_boot_stm32h5_flash.c`: `test_a_sector_in_bank_2_is_erased_through_bksel`; `scripts/test_stm32h5_boot_only_flash.py`: `BootFlashStaysBootOnly.test_no_stm32h5_application_links_boot_flash` |
| 9 | Peripherals of the default image beyond the row's text: EEPROM on bank 2, ADC1, PWM, tone, I2C4 (off by default) | done | `src/hal/cortex-m/stm32h5/hal_eeprom.c`, `ee_flash.c`, `hal_adc.c`, `hal_pwm.c`, `hal_tone.c`, `hal_bus.c` | `test/unit/test_stm32h5_eeprom.c`: `test_the_user_sector_is_bank_2s_last`; `test/unit/test_stm32h5_adc.c`: `test_each_channel_is_one_conversion_of_its_12_bits`; `test/unit/test_stm32h5_pwm.c`: `test_duty_128_is_half`; `test/unit/test_stm32h5_tone.c`: `test_start_programs_the_divider_and_toggle_mode`; `test/unit/test_stm32h5_i2c.c`: `test_write_then_read_is_a_repeated_start` |
| 10 | NUCLEO-H563ZI as the secondary target (board id 0x47, console USART3) | done (built, host-tested; not run on the board): data and host tests; cross-built by CI, `.github/workflows/ci.yml` job `cortex-m`, step `make firmware BOARD=nucleo-h563zi (toolchain image)` (#599); a tfw-boot row, built by `make bootloader-check`, and its signed set, never flashed (#1891) | `boards/nucleo-h563zi/board_profile.h`, `boards/nucleo-h563zi/board.c`; `mk/boot.mk` (row `nucleo-h563zi:soft:soft:p256-soft:0:0`); `boot/hal/cortex-m/stm32h5/boot_uart.c` | `test/unit/test_board_nucleo-h563zi.c`: `test_the_console_is_usart3_on_pd8_pd9`; `test/unit/test_stm32h5_uart_usart3.c`: `test_init_enables_irq60_only`; `boot/hal/cortex-m/stm32h5/test/test_boot_h5_uart.c`: `test_the_boot_uart_is_the_boards_console`; `scripts/test_cortex_m_dk_set.py`: `test_the_nucleo_set_is_built_and_signed`; `scripts/test_cortex_m_flash.py`: `test_bench_flash_writes_the_nucleo_set_after_a_record` |
| 11 | Onboarding: read-only factory record before any write; flash refused without it; restore writes the record back; no option-byte operation (section 4) | done (host-tested; run on the board with pyOCD, not with `stm32cubeprog`: board page, "Feature matrix") | `mk/arch/cortex-m.mk` (`board-record`, `flash`, `board-restore`), `boards/stm32h573i-dk/profile.mk` (`CM_FLASH_TOOL := stm32cubeprog`) | `scripts/test_cortex_m_flash.py`: `TestRecordWriteRestore.test_stm32h573i_dk`, `TestRefusals.test_write_without_record_is_refused`, `TestDryRun.test_no_refused_operation_in_any_line` |
| 12 | Runs on the STM32H573I-DK (console, `CAPS`, tfw-boot verify and boot) | partial: ran on the board (#535; `docs/boards/stm32h573i-dk.md`, "Bench run" and "Feature matrix"): console, `CAPS` (board 0x43, root of trust software), tfw-boot's P-256 verify then boot of the bench image, and the hw-test rows (`boardImages` and `peerBoards` carry `stm32h573i-dk`). Still open there: the plain `make boot-flash` and `make flash` path leaves the board silent (no provisioning step for a Cortex-M silicon board; `make cortex-m-dk-image` builds the signed set), and no tampered-image refusal is recorded | `boards/stm32h573i-dk/`, `mk/arch/cortex-m.mk` (`boot-flash`, `flash`) | the bench run on the board page; `test/integration/cortex-m/cm_image.c` signs the bench image |
| 13 | Enrols over Ethernet through the MCU's MAC (no W5x00) | partial: the MAC, PHY, frames and DHCP lease verified on the board, and tfw-wire over an inbound TCP listener (#582) (`docs/boards/stm32h573i-dk.md`, "The board": Ethernet PHY to tfw-wire over TCP); lwIP per [`adr-stm32h5-ethernet.md`](adr-stm32h5-ethernet.md). Not verified: the outbound transport, `make hw-test PORT=tcp-listen:<host-port>` (the page's "to re-run"); enrolment over it waits on rows 14 and 19 | `src/hal/cortex-m/stm32h5/hal_eth_mdio.c`, `hal_eth_mac.c`, `hal_eth_wire_tcp.c`, `src/hal/cortex-m/stm32h5/lwipopts.h` | `test/unit/test_h5_eth_mdio.c`, `test/unit/test_h5_eth_mac.c`, `test/unit/test_h5_wire_connect.c`, `test/unit/test_h5_netif.c` |
| 14 | Cortex-M33 TrustZone secure world: ADR #15 (b1), TF-M Profile Medium with our DICE partition, MCUboot as BL2 | partial (built in CI, host-tested; never run on the board; #608): `make tfm-secure BOARD=stm32h573i-dk` builds BL2 and TF-M v2.3.1's `stm/stm32h573i_dk` with our DICE partition, link only, in `.github/workflows/ci.yml` job `tfm-secure`, step `make tfm-secure BOARD=stm32h573i-dk, size check, measure, layout (toolchain image)`; the partition's size is in [`../cortex-m/engineering.md`](../cortex-m/engineering.md), remaining slice 2. BL2 is built to program no option byte (`src/tz/tfm/bl2_no_option_bytes.h`), so it is a development build that runs without WRP and HDP. `make tfm-image-set` and `make tfm-flash` are in place and never run; `make tfm-flash` refuses while the newest board record does not show TZEN `0xB4` (`boards/stm32h573i-dk/profile.mk` `TFM_TZEN_ON`) and the secure boot address of the set's BL2 (SECBOOTADD `0xC0100`), and refuses any set whose BL2 programs option bytes (`BL2_SETS_OB=1`, `mk/arch/cortex-m-targets.mk`). The board's current TZEN is on the board page (["The port"](../boards/stm32h573i-dk.md#the-port), row "Security state"); the default image is the non-TF-M one (`src/hal/cortex-m/stm32h5/soc_regs.h`). The owner lets a lane set TZEN, SECBOOTADD and the secure watermarks on this dev board and set them back; nothing permanent, and no recipe writes them (`docs/boards/stm32h573i-dk.md`, "TF-M bench run", step 2). Open: the bench run, `docs/boards/stm32h573i-dk.md` "TF-M bench run (slice 9)" | `src/tz/tfm/` (`dice_partition_tfm.c`, `tfw_dice.yaml`, `CMakeLists.txt`, `bl2_no_option_bytes.h`), `src/tz/dice_core.c`, `scripts/tfm-build.sh`, `scripts/tfm-bl2-no-option-bytes.cmake`, `scripts/tfm-pins.sh`, `scripts/tfm-secure-check.sh`, `scripts/tfm-flash-layout.sh`, `mk/arch/cortex-m-targets.mk` (`tfm-image-set`, `tfm-flash`) | `test/unit/test_dice_partition.c`, `test/unit/test_dice_core.c`, `scripts/test_tfm_build.py`, `scripts/test_tfm_secure_check.py`, `scripts/test_tfm_flash_mk.py`, `scripts/test_tfm_measure.py`; on the board, `xkms/e2e/tfm_wire_test.go` under the board page's step 6 (never run) |
| 15 | Hardware crypto as a tier beside `soft`: `CRYPTO=stm32h5`, the HASH and the PKA | partial (built in CI, host-tested; the PKA verify and the HASH SHA-256 not run on the kit): job `cortex-m`, step `make firmware BOARD=stm32h573i-dk CRYPTO=stm32h5 (toolchain image)`; `docs/boards/stm32h573i-dk.md`, "Hardware crypto on the kit" | `src/crypto/stm32h5/` | `test/unit/test_h5_hash.c` `test_h5_hash_of_the_empty_message`; `test/unit/test_h5_pka.c`, `test/unit/test_h5_crypto_provider.c` |
| 17 | Factory device certificate as the DeviceID's endorsement | not started (open question 4; unconfirmed in any ST document; go-xkms) | none | none |
| 18 | NUCLEO-H563ZI proves our own secure world and software crypto on a part without ST's services | decided: no secure world on this board. TF-M v2.3.1 has no platform for the NUCLEO-H563ZI, so it stays on the soft tier, tfw-boot and the application (`docs/plans/608.md` Q5). The row #590 `TZ=1` split names it (`boards/nucleo-h563zi/profile.mk` `TZ_MAP`, `src/hal/cortex-m/tz/tz_map_nucleo_h563zi.h`, `mk/arch/cortex-m-targets.mk` `tz-firmware`); CI builds it in `make integration-test-cortex-m`, and it has not run on the board | `boards/nucleo-h563zi/profile.mk` (`TZ_MAP`) | `test/unit/test_tz_regions.c`, built with that map as `test_tz_regions_nucleo_h563zi` (`mk/host.mk`); `scripts/test_qemu_tz_run.py`: `test_the_cortex_m_target_builds_and_runs_the_tz_split` |
| 19 | DICE layer 0 and UDS on the part (open questions 2, 3) | not started | none | none |
| 20 | Every "to confirm" replaced by a cited ST document section (open question 9) | not started (needs network access to st.com) | none | none |

### Test strategy

The table above names the tests of each requirement, and
[`../plans/599.md`](../plans/599.md) has the tests of its slices. This table
lists only the missing cases. No QEMU machine models the STM32H5, so a case is
either host or bench.

| # | Tier | Existing test | Missing case | Pass condition |
|---|---|---|---|---|
| 3 | bench | `test/unit/test_stm32h5_soc.c`: `test_arm_timeout_is_4_seconds` | stop feeding the watchdog and time the reset | the reset falls within the LSI's stated tolerance of 4 s; the reset cause is the watchdog |
| 9 | bench | `test/unit/test_stm32h5_adc.c`: `test_each_channel_is_one_conversion_of_its_12_bits`; `test/unit/test_stm32h5_i2c.c`: `test_write_then_read_is_a_repeated_start` | a known voltage on A0; a known device on I2C4 | the reading is within the ADC's stated error; the device acknowledges and its data is correct |
| 10 | bench | `test/unit/test_board_nucleo-h563zi.c`: `test_the_console_is_usart3_on_pd8_pd9` | the first run on the NUCLEO-H563ZI, after its factory record | `CAPS` answers on USART3 with board id 0x47 and a software root of trust |
| 12 | bench | none for this board | the signed image set with one application byte changed | tfw-boot refuses the image and the application does not start; the unchanged set then boots |
| 13 | bench | `test/unit/test_h5_wire_connect.c`: `test_the_device_dials_the_block_endpoint_and_binds_nothing` | `make hw-test PORT=tcp-listen:<host-port>` | the board dials the host and every selected row passes |
| 14 | bench | `test/unit/test_dice_partition.c`: `test_attest_is_the_cores_with_the_partitions_counter_and_clock`; `scripts/test_tfm_flash_mk.py`: `test_refuses_a_bl2_that_sets_option_bytes`, `test_refuses_tzen_off`, `test_refuses_a_boot_address_that_is_not_bl2s` | `xkms/e2e/tfm_wire_test.go`: `TestTFMWire` under the board page's step 6, `make hw-test BOARD=stm32h573i-dk PORT=<port> CM_PROBE_SERIAL=<serial> HW_TFM=1 DEVICEID=<hex 64 bytes> APP_REFERENCE=<hex 32 bytes> [CRI_DIGEST=<hex 32 bytes>]`. The run sets TZEN, SECBOOTADD and the secure watermarks under the owner's standing permission for this dev board (row 14) and sets them back after; any other option byte needs the owner's written decision | the test passes; the option bytes afterwards equal the record taken before |
| 15 | bench | `test/unit/test_h5_pka.c`: `test_h5_pka_verifies_a_soft_signature`, `test_h5_pka_rejects_a_flipped_s`; `test/unit/test_h5_hash.c`: `test_h5_hash_of_abc` | an image that reaches the PKA verify and the HASH on the board | the PKA accepts the good signature and rejects the changed one; the digest equals the software one; neither falls back to software |
| 18 | host | `test/unit/test_tz_regions.c`: `test_board_table_passes`; `scripts/test_qemu_tz_run.py`: `test_the_cortex_m_target_builds_and_runs_the_tz_split` | CI's `make integration-test-cortex-m`, which runs `make tz-firmware BOARD=nucleo-h563zi` | the target builds the images; removing the build from it fails the script test |
| 19 | host, then bench | `test/unit/test_dice_core.c`: `test_soft_deviceid_pub_is_the_pinned_point` | blocked by open questions 2 and 3: layer 0 over a model of the chosen UDS store | the DeviceID equals the pinned point and does not change with the application |

Apart from the TZEN, SECBOOTADD and secure watermark settings of row 14, any
bench case that writes an option byte, OTP, a lock or the product state needs
the owner's written decision, and none is a routine test. Enrolment over
Ethernet (13) also waits for rows 14 and 19.

### Remaining slices

1. **Done.** Build the NUCLEO-H563ZI in CI: `make firmware
   BOARD=nucleo-h563zi CRYPTO=soft` runs in `.github/workflows/ci.yml`, job
   `cortex-m`, step `make firmware BOARD=nucleo-h563zi (toolchain image)`,
   beside the STM32H573I-DK's steps; the CI step itself proves it (row 10).
2. **Done.** First run on the STM32H573I-DK:
   `make board-record`, `make boot-flash` and `make flash`, `CAPS` (board 0x43,
   tier soft) recorded in `docs/boards/stm32h573i-dk.md`, "Bench run" (row 12).
   Not recorded there: a tfw-boot refusal of a tampered image. The plain
   `make boot-flash` and `make flash` path leaves the board silent without a
   provisioning step.
3. The same first run on the NUCLEO-H563ZI, recorded in
   `docs/boards/nucleo-h563zi.md`: `make board-record`, `make cortex-m-dk-image`
   and `make bench-flash`, then `make hw-test` (row 10); needs hardware.
4. Replace every "to confirm" in this ADR and `docs/boards/stm32h573i-dk.md`
   with cited sections of RM0481, DS14121, UM3143, UM3254, UM3238 and UM2237;
   needs a lane with network access (open question 9), docs only.
5. **Done.** An Ethernet MAC driver for the STM32H5:
   `src/hal/cortex-m/stm32h5/hal_eth_mac.c` with lwIP under
   [`adr-stm32h5-ethernet.md`](adr-stm32h5-ethernet.md), host-tested by
   `test/unit/test_h5_eth_mac.c`, and verified on the board
   (`docs/boards/stm32h573i-dk.md`, "The board", row 13). Not verified: the
   outbound transport (`make hw-test PORT=tcp-listen:<host-port>`).
6. **Built, not run.** The M33 secure world on this board: upstream
   TF-M Profile Medium with our DICE partition, MCUboot as BL2, per ADR #15
   (b1)
   ([`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md), its decision
   and slices (a) to (d)); not ST's Secure Manager.
   On main: `make tfm-secure BOARD=stm32h573i-dk` (`src/tz/tfm/`,
   `scripts/tfm-build.sh`), run by `.github/workflows/ci.yml` job
   `tfm-secure` with `scripts/tfm-secure-check.sh` and
   `scripts/tfm-measure.sh` (row 14); `make tfm-image-set` and
   `make tfm-flash` in `mk/arch/cortex-m-targets.mk`, held by
   `scripts/test_tfm_flash_mk.py`. Left: the bench run in
   `docs/boards/stm32h573i-dk.md`, "TF-M bench run (slice 9)" (`docs/plans/608.md`
   slice 9): a board record; TZEN, SECBOOTADD and the secure watermarks set,
   which the owner allows a lane on this dev board and which are set back from
   the record; then `make tfm-flash` and
   `make hw-test BOARD=stm32h573i-dk PORT=<port> CM_PROBE_SERIAL=<serial>
   HW_TFM=1 DEVICEID=<hex X||Y> APP_REFERENCE=<hex 32 bytes>
   [CRI_DIGEST=<hex 32 bytes>]` (`xkms/e2e/tfm_wire_test.go`).
   `make tfm-flash` reads the newest board record and writes nothing unless it
   shows TZEN on and the secure boot address of the set's BL2. A record that
   shows TZEN off, or another boot address, sends the reader to the board
   page's "TF-M bench run", step 2; one that does not show a value asks for a
   new record. It also refuses a set whose BL2 programs option bytes;
   `scripts/tfm-build.sh` builds this board's BL2 to program none, which makes
   it a development build without WRP and HDP. Still gated there:
   `TFM_NS_IMAGE` (our firmware linked for TF-M's non-secure slot) and plan
   questions Q6, Q7 and Q8.
7. DICE layer 0 and the UDS on the part (open question 3), then
   enrolment (device-attest-01) over Ethernet; blocked on slice 6's bench
   run, the outbound transport's run (slice 5) and `docs/plans/608.md` Q6.
   No OTP, fuse or lock write for a UDS before the first v1 release
   candidate.
8. **Done.** Hardware crypto as a tier beside `soft`: the
   `CRYPTO=stm32h5` tier (`src/crypto/stm32h5/`, the HASH and the PKA), built
   in CI by job `cortex-m`, step `make firmware BOARD=stm32h573i-dk
   CRYPTO=stm32h5 (toolchain image)` (row 15). Not run on the kit: the PKA
   verify and the HASH SHA-256 (`docs/boards/stm32h573i-dk.md`, "Hardware
   crypto on the kit"); placing it under slice 6's secure world waits on it.
9. The factory device certificate (open question 4): not the identity root
   under [`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md), which derives the DeviceID in our secure world; whether
   the part carries one stays a hardware fact to confirm.
10. Reconcile the SPEC row's NUCLEO-H563ZI clause ("the same secure world",
    TF-M) with the missing TF-M platform for that board, or rule it a named
    exception for parts without a TF-M port; an owner change to
    `docs/SPEC.md`, not a lane's.

## 1. What the board is for

The board serves the SPEC row **`stm32h5`** (in progress), as its **reference
board**: the Cortex-M33 target with hardware crypto. The row states that ST's
Secure Manager is not used; neither it nor a factory device
certificate is the secure world or the identity root
([`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md)). It is to enrol over the Ethernet on the board, so it needs no
W5x00 module; enrolment is not built yet (slice 7). Its sibling target in the same row, the NUCLEO-H563ZI, proves the same
secure world with software crypto on a part without ST's secure services; that board is not
onboarded by this ADR. Through ADR #14 the board also serves the `cortex-m`
row, as its second target.

## 2. Root of trust, and the map onto TCG DICE

### What the part provides (from ST's documents, all to confirm)

| Facility | What it is | Source |
|---|---|---|
| Immutable root of trust | ST's boot ROM. ST names an ST-provided immutable root of trust (STiRoT) and an OEM-provided one (OEMiRoT) as the two secure boot paths of the H573 | RM0481, section to confirm; UM3254, section to confirm |
| TrustZone-M | Armv8-M Security Extension: SAU/IDAU, with the flash and SRAM security attribution set by the secure world (ADR #14 decision 1 names MPCBB and TZSC) | RM0481, section to confirm |
| Product state | the part's lifecycle, held in option bytes, which sets what debug and flash access remain. Its states, which transitions are allowed, and which of them erase or are irreversible, are **to confirm** from RM0481 | RM0481, section to confirm |
| HDP | the hide-protection area: boot code that hides itself from later code before handing over, so later stages cannot read it. Its levels and how they advance are **to confirm** | RM0481, section to confirm |
| Secure firmware install (SFI) | ST's encrypted install of firmware and option bytes into a part in the provisioning state, driven by STM32CubeProgrammer | RM0481 and UM2237, sections to confirm; the SFI application note's number is to confirm |
| Secure Manager | ST's PSA-compatible secure world (secure boot, crypto, internal trusted storage, initial attestation, firmware update), whose access kit is export-controlled. **Not taken** as our secure world | UM3254, section to confirm; board page |

### The map onto DICE, as candidates only

[`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md) settles the rows
that named the Secure Manager: the DICE layer, the measurement of the next
layer and the DeviceID and alias keys are in our DICE partition under TF-M.
The table keeps every candidate, with the ones not taken marked.

TCG's DICE hardware requirements (Revision 78) ask for a Unique Device Secret
readable only by the DICE engine, and for a first-layer CDI derived from that
secret and a measurement of the next layer (§5, form (2) of which is ours on
AVR). On this part each element has more than one candidate:

| DICE element | Candidates on the STM32H573 | Bears on |
|---|---|---|
| DICE engine (immutable) | the boot ROM's STiRoT path, or an OEMiRoT we write, installed in a hidden area | open questions 1, 2 |
| UDS | a hardware unique key reachable only by secure code before HDP closes (whether the H573 has one usable this way is to confirm in RM0481), or a secret we provision through SFI | open question 3 |
| Measurement of the next layer | taken by STiRoT, by the Secure Manager (not taken), or by our layer 0 | open question 2 |
| Isolation of the CDI from later layers | HDP, the TrustZone boundary, or both | open question 3 |
| DeviceID and alias | the Secure Manager's initial attestation key (not taken), or a key in our TF-M partition (ADR #15 (b1), accepted) | open questions 2, 4 |

What does not change on any candidate: the device signs only the three fixed
structures (`docs/dice-attestation/architecture.md`), the alias certificate
carries `tcg-dice-UCCS-evidence` (DICE Attestation Architecture, Revision 23,
§6.1.4), and the DICE certificate profile and its verification are go-xkms's.

## 3. Where the board sits against ADR #14 and ADR #15

Both ADRs are ACCEPTED (the i.MX 95 M7 reference part, `mps2-an505` in CI,
(b1) on the M33, MPU-only on the M7); this section restates what each says about this board
and decides nothing.

- **ADR #14** makes the i.MX 95's M7 the reference part and the STM32H5 the
  second target (decision 1). Its HAL table leaves the boot stage on the M33
  boards to ADR #15's model, and picks QEMU `mps2-an505` as the CI
  machine.
- **ADR #15** decides, for the M33, (b1): TF-M Profile Medium with our DICE
  attestation code as an Application RoT partition in the secure world, MCUboot
  as BL2. It names this board as TF-M's upstream platform. Whether our
  partition sits on ST's Secure Manager or on upstream TF-M was its open
  question 2, the `stm32h5` row's open decision, and is closed: no vendor
  secure world, and upstream TF-M Profile Medium with our DICE partition
  ([`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md)). Our own secure
  world, ADR #15 (a), is held in reserve for M33 parts TF-M has no port for; it
  is not an option on this board.
- Under (b1) MCUboot, not tfw-boot, boots this board
  (ADR #15: "Under (b1), tfw-boot runs on neither bench board"), so ADR #14's
  HAL table and ADR #15 agree. The Secure Manager option, under which the boot
  chain would have been ST's, is not taken.

## 4. Onboarding on the bench host

These steps record the board's factory state and nothing more. No step writes
the part.

1. **Cabling.** The owner cables the board. A request goes to the owner through
   the CA, never directly: the STLINK-V3EC USB connector to the bench host for debug
   and the Virtual COM port, and, when a later slice needs it, the Ethernet port
   to the bench network.
2. **One device per lane.** One lane holds this board at a time, and the lane
   launch names its device. No other lane opens its STLINK while it does.
3. **The factory record, read-out only.** The lane runs
   `make board-record BOARD=stm32h573i-dk CM_PROBE_SERIAL=<serial>`. With ST's
   own tool, `STM32_Programmer_CLI` (UM2237), connected by
   `-c port=SWD sn=<serial>`, it saves:
   - the option bytes and the product state, as `-ob displ` prints them, to
     `<record>.optionbytes.txt`;
   - the whole flash, `FLASH_TOTAL` bytes from `CM_FLASH_BASE` (`-u`), to
     `<record>.flash.bin` with its SHA-256, for the restore below.

   Nothing is written, erased, or unlocked. A read-out shorter than the whole
   flash is kept as `<record>.flash.bin.short` and is not a record. Probe
   arguments that name an erase, option-byte, protection, lock, OTP or fuse
   operation are refused. The commands are `cm_extra_stm32cubeprog` and
   `cm_read_stm32cubeprog` in `mk/arch/cortex-m.mk`.
4. **Where the record lives.** In `CM_RECORD_DIR` (default `build/records`),
   which git ignores; never committed. The repo
   carries no bench serial number, no MAC address, no IP address and no host
   name; the board page carries only vendor facts.
5. **Restore.** The record exists so that the board can be returned to its
   factory image with ST's own tools. A restore writes only what the record
   read, and only after the owner rules how (open question 6).
6. **Never a regression.** No lane changes the product state or the option
   bytes, in either direction, without an owner decision for that board. The
   owner has decided it for TZEN and the secure watermark on this board (row
   14): a lane may set and regress them. A product
   state transition can erase the part or be irreversible (RM0481, to confirm),
   so a lane that finds itself needing one stops and reports.

## Open questions for the owner

None is decided here. ADRs #14 and #15 are accepted: the M33 secure world is
TF-M Profile Medium with our DICE attestation partition (ADR #15 (b1)), so our
own secure world (ADR #15 (a)) is not offered for this board.

1. **Closed: which secure world.** TF-M Profile Medium with our DICE
   partition; not ST's Secure Manager, no PSA token
   ([`adr-mcu-dice-attestation.md`](adr-mcu-dice-attestation.md)).
2. **Closed: DICE layer 0.** Ours, in our secure world, which
   measures the next layer and derives the CDI; not the Secure Manager's.
3. **The UDS.** Which secret is the UDS, who provisions it (ST at the factory, or
   our bench through SFI and `tfwprov`), and does HDP alone isolate it from the
   layers after layer 0?
4. **The factory device certificate.** No ST document read confirms that the
   part carries one. If it exists, is it the DeviceID's
   endorsement, and does go-xkms have to accept ST's chain? That would be a gap
   filed against go-xkms, not worked here.
5. **Moot: the Secure Manager's licence and export control.** The Secure
   Manager is not taken. The question was: the access kit
   X-CUBE-SEC-M-H5 is export-controlled. May the project take it, and do its
   non-secure interface libraries pass the field-of-use check against
   AGPL-3.0-or-later (ADR #15 open question 2)?
6. **Restore and product state.** May a lane ever restore the factory image, or
   does only the owner? Is any product state transition, including the one SFI
   needs, allowed on this board, and on whose decision?
7. **The TCG DICE text.** The DICE specifications are listed in
   `docs/reference/` by title and URL only. Is that enough for a port that
   implements them, or must the revision a port reads be pinned elsewhere?
8. **Board id.** Answered: `0x43` (requirement 1).
9. **The ST documents.** RM0481, DS14121, UM3143, UM3254, UM3238 and UM2237 have
   not been read. Should a lane with network access fetch them and replace every
   "to confirm" here and on the board page before the port starts?

## Follow-ups (proposed, not filed)

- The `stm32h5` row in `docs/SPEC.md` gives the NUCLEO-H563ZI "the same
  secure world", which TF-M v2.3.1 has no platform for (requirement 18);
  reconciling them is a SPEC change for the owner, not this ADR's.
- ADR #15 follow-up F3 (`architecture.md` §6 and the `cortex-m` and
  `stm32h5` SPEC rows) is a SPEC change for the owner, not this ADR's.
- The first slice of the port reads the ST documents above at their current
  revisions and replaces every "to confirm" with a cited section.
