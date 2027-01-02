# OTA — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

Covers the code on main; the open work is in #618. The design, the state
table and the measured sizes are in [architecture.md](architecture.md); the
decisions in the [ADR](adr-ota-image-format-and-trust.md).

## Requirements (the row on main)

Checked against SPEC row `ota` (`docs/SPEC.md`), one line per
requirement of the row's text. A C test is `file: function`, a Go test
`file: TestName`; a make target stands in where the requirement is about what
CI runs. "none" means no test that proves it.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| 1 | Signed update of the whole image, firmware and application together | done | `tools/image-seal/`, `boot/boot_image.c` | `test/unit/test_image_seal.c: test_a_sealed_region_boots_under_tfw_boot` |
| 2 | Over serial | done | `src/core/ota_stage.c`, `boot/boot_stage.c` | `sdk/go/cmd/tfwctl/ota_stage_simavr_test.go: TestOTAStageThroughTfwBoot` |
| 3 | Over TCP through the W5100 | done | `src/proto/link_eth.c`, `src/core/ota_stage.c` | `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestEthernetStagesAnImage`; `make integration-test-boot` (W5100 and W5500 models) |
| 4 | Over TCP through the W5500 | partial | `src/proto/link_eth.c` | `make integration-test-boot` (W5500 model, under simavr); a real network: bench only (remaining 10) |
| 5 | One update path per image, chosen by object list, never `#if` | done | `mk/firmware.mk`, `mk/boot.mk` (`make bootloader` refuses `BOOT_OTA=1 BOOT_STORE=1` on every board) | `scripts/test_boot_onepath.py: BootOnePath.test_both_paths_are_refused_with_the_two_choices` |
| 6 | AVR: the application stages into the external SPI store; tfw-boot verifies and copies | done | `src/core/ota_stage.c`, `boot/boot_stage.c` | `test/unit/boot/test_boot_stage.c: test_a_valid_image_copies_and_enters_its_trial` |
| 7 | ATmega2560: A/B slots by swap-move | done | `boot/boot_swap.c` | `test/unit/boot/test_boot_swap.c: test_an_image_refused_in_the_secondary_is_never_swapped`; `test/unit/boot/test_boot_swap.c: test_a_cut_at_any_page_resumes` |
| 8 | ATmega328P: one internal slot, the backup in the store (row limit: no restore, option (a)) | partial | `boot/boot_swap_none.c`, `boards/atmega328p/profile.mk` (`BOOT_PREV`) | none: the store row overflows its boot section by 1 484 B and is not in `BOOT_SUPPORTED` (remaining 1) |
| 9 | ATmega32U4: one internal slot with the restore from the store | partial | `boot/boot_prev.c` (written, on no supported row: 1 710 B over its 4 096-byte boot section, [below](#the-32u4-measured)) | none on a supported row (remaining 2) |
| 10 | ATtiny85: no OTA | done | nothing linked | none: a decision |
| 11 | Cortex-M33: MCUboot, TF-M and PSA Firmware Update composed | partial | `src/tz/ota_fwu_psa.c` (`OTA_BEGIN` to `OTA_CONFIRM` over PSA Firmware Update), `src/tz/ota_fwu_record.c` (the update record), `src/tz/mcuboot_image.c`; `make tfm-ota-image` builds the update. No image links them, and no board names `TFM_OTA_SRCS` | `test/unit/test_ota_fwu_psa.c: test_activate_installs_only_after_the_gate`; `test/unit/test_ota_fwu_psa.c: test_end_accepts_a_trailer_that_describes_the_image`; `test/unit/test_ota_fwu_psa.c: test_confirm_accepts_and_cleans`; `test/unit/test_ota_fwu_psa.c: test_a_reverted_trial_reports_fell_back`; `scripts/test_tfm_ota_image_mk.py`; a run on a target: none (remaining 5) |
| 12 | Generic Cortex-M port: the same swap-move as boot-HAL data | done | `boot/boot_swap.c`, `boot/hal/cortex-m/boot_slots.h` | `sdk/go/cmd/tfwctl/ota_ab_qemu_test.go: TestQEMUABRollback`; `sdk/go/cmd/tfwctl/ota_ab_qemu_test.go: TestQEMUABFloor` |
| 13 | ESP32-P4: ESP-IDF's OTA composed (#48) | done | `src/hal/esp32/hal_ota.c` | `test/unit/test_esp_ota.c: test_info_reports_the_running_slot_and_the_session`; `test/unit/test_esp_ota.c: test_auth_activate_and_confirm_are_on_the_wire` |
| 14 | i.MX 95 M7: AHAB composed (#15) | partial | `src/core/ota_gate_imx95.c`: the application's check of the trailer, the manifest and the floor; no image links it yet, because the board names no `OTA_STORE` | `test/unit/test_imx95_ota_gate.c: test_a_sequence_below_the_floor_is_refused`; the composition itself: none (remaining 6) |
| 15 | Trailer v1 with the board id; tfw-boot refuses another board's image | done | `boot/boot_image.c`, `boot/boot_policy.c` | `test/unit/boot/test_boot_policy.c: test_a_signed_image_for_another_board_is_refused`; `test/unit/boot/test_boot_policy.c: test_a_relabelled_board_id_is_refused` |
| 16 | ESP32-P4: the trailer inside the signed image | done | `boot/hal/esp32/boot_l0.c` | `test/unit/boot/test_boot_l0_esp32.c: test_another_boards_image_is_refused` |
| 17 | Composed platforms: the trailer beside the vendor's signature | partial | the i.MX 95's gate reads the trailer and verifies its signature (`src/core/ota_gate_imx95.c`); the Cortex-M33's session does the same at `OTA_ACTIVATE` (`src/core/ota_gate_trailer.c`, called by `src/tz/ota_fwu_psa.c`). No image links either | `test/unit/test_imx95_ota_gate.c: test_a_signed_trailer_and_envelope_pass`; `test/unit/test_imx95_ota_gate.c: test_a_trailer_for_another_board_is_refused`; `test/unit/test_ota_fwu_psa.c: test_activate_refuses_a_bad_trailer_signature_and_installs_nothing` (remaining 5, 6) |
| 18 | SUIT-subset manifest (ES256, SHA-256) checked before activation: ATmega2560 element tier, in the application at `OTA_ACTIVATE` | done | `src/core/ota_manifest.c`, `src/core/suit.c` (`tfw_suit_gate`) | `test/unit/test_ota_manifest.c: test_a_good_manifest_activates`; `test/unit/test_ota_manifest.c: test_another_boards_class_id_is_refused`; `sdk/go/cmd/tfwctl/e2e_ota_manifest_test.go: TestE2EOTAManifestAcceptsAnImageItNames` |
| 19 | The same, ESP32 layer 0 | done | `boot/hal/esp32/boot_l0.c` | `test/unit/boot/test_boot_l0_esp32.c: test_a_manifest_sequence_below_the_floor_is_refused` |
| 20 | The same, soft tier | not started | none: `tfw-boot` reads no manifest yet. It is to check it on the Cortex-M boards, under the image key it links ([plan 1807](../plans/1807.md), slices 6 and 8); the ATmega2560's soft row takes no update | none (remaining 4) |
| 21 | The 4 KB parts (328P, 32U4) trailer-only; `make` refuses `OTA_MANIFEST=1` there | done | `mk/firmware.mk`, `src/core/ota_manifest_none.c` | `scripts/test_manifest_refused.py` |
| 22 | The envelope travels after the image, a u16 length first, counted in `OTA_BEGIN`'s total | done | `tools/image-seal/` | `test/unit/test_image_seal.c: test_the_envelope_follows_the_image_with_its_length`; `test/unit/test_image_seal.c: test_an_envelope_counts_in_the_stream_length` |
| 23 | A sequence below the rollback floor refused at `OTA_ACTIVATE` | done | `src/core/ota_manifest.c` | `test/unit/test_ota_manifest.c: test_a_sequence_below_the_floor_is_refused` |
| 24 | tfw-boot checks the `OTA_ACTIVATE` authorization at reset (#137) | done | `boot/boot_cose.c`, `boot/boot_stage.c`, `boot/boot_trial.c` | `test/unit/boot/test_boot_stage.c: test_an_authorized_image_is_taken_over_the_sig_structure`; `test/unit/boot/test_boot_stage.c: test_a_missing_authorization_clears_the_mark` |
| 25 | ATmega2560: tfw-boot checks `OTA_CONFIRM` from the request at EEPROM `0x0EA` (#231) | done | `boot/boot_swap.c` (`confirm_requested()`, the signature check), `boot/boot_request.c`, `boot/boot_trial.c` | `test/unit/boot/test_boot_swap.c: test_a_signed_confirm_request_settles_the_trial`; `test/unit/boot/test_boot_swap.c: test_a_confirm_request_with_a_wrong_signature_fails_the_trial`; `test/unit/boot/test_boot_swap.c: test_a_confirm_signed_for_another_measurement_fails_the_trial`; `test/unit/boot/boot_main/test_boot_main.c: test_a_confirmed_trial_settles_its_version_and_checks_the_new_floor` |
| 26 | The authorization: COSE_Sign1 ES256 over a detached payload naming action, measurement and version, on every tier | done: on the ESP32 `OTA_CONFIRM` writes the confirm request to `tfw_auth` and layer 0 verifies it at the next reset before it raises the `tfw_floor` record to the slot's version and then writes the entry `VALID` (`tfw_otactl_cmd_confirm` in `src/hal/esp32/hal_ota.c`, `settle_trial` and `tfw_l0_floor_commit` in `boot/hal/esp32/boot_l0.c`; [api.md](api.md), "ESP32") | `boot/boot_cose.c` | `test/unit/boot/test_boot_l0_esp32.c: test_a_signed_confirm_request_confirms`; `test/unit/boot/test_boot_l0_esp32.c: test_a_confirm_request_by_another_key_is_unconfirmed`; `test/unit/boot/test_boot_l0_esp32.c: test_a_confirm_request_with_a_bad_signature_is_refused`; `sdk/go/cmd/tfwctl/ota_activate_sig_test.go: TestActivateSigStructureMatchesTheVector`; `sdk/go/cmd/tfwctl/ota_activate_sig_test.go: TestConfirmSigStructureIsTfwBoots`; `sdk/go/cmd/tfwctl/e2e_ota_round_test.go: TestE2EOTARoundActivateSignedForAnotherMeasurementIsRefused`; `test/unit/boot/test_boot_l0_esp32_mutate.c: test_a_confirmed_trial_is_written_valid_before_the_choice`; `test/unit/boot/test_boot_l0_esp32_mutate.c: test_an_unconfirmed_trial_is_left_to_be_aborted`; `test/unit/boot/test_boot_l0_esp32_mutate.c: test_a_trial_slot_that_fails_the_gate_is_not_confirmed`; `test/unit/test_esp_ota.c: test_confirm_writes_the_request_and_the_trial_stays`; `test/unit/test_esp_ota.c: test_a_failing_confirm_leaves_the_trial_on`; `test/unit/test_esp_ota.c: test_a_confirm_does_not_stop_the_deadline_reset`; `test/integration/esp32/qemu_test.py: confirmed` (layer 0 verifies the confirm and raises the `tfw_floor` record to its version, floor 2), `floor_rounds` (on the esp32, the record alone: a lower version refused at `OTA_ACTIVATE` and at boot, an unconfirmed trial leaves the floor) (`make esp32-qemu-test`, #52) |
| 27 | `OTA_AUTH` (0x6F) before the command; without it `TFW_ERR_AUTH_REQUIRED` (17) | done | `src/core/ota_auth.c` | `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestFirmwareOTAAuthLetsTheCommandPastTheGate`; `test/unit/test_esp_ota.c: test_confirm_needs_an_ota_auth_just_before` |
| 28 | The element tier keeps its operator session and adds the check | done | `src/core/ota_auth.c` | `test/unit/test_ota_auth_mutate.c: test_the_element_session_and_ota_auth_are_each_needed_to_activate` |
| 29 | One trial boot within the per-board timeout; the 8 s watchdog armed before the jump, re-armed and petted in the application | done | `boot/boot_trial.c`, `src/core/ota_trial.c` | `test/unit/boot/test_boot_main.c: test_a_new_image_boots_on_trial_armed_before_the_watchdog_and_the_jump`; `test/unit/test_ota_trial.c: test_a_trial_boot_rearms_and_pets`; `test/unit/test_ota_trial.c: test_the_deadline_resets_and_not_before` |
| 30 | The control plane confirms after attestation | partial | `src/core/ota_ctl.c` (device side); the control plane is go-trusted-platform's | `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestE2EOTAConfirmsARunningTrial` (device side only) |
| 31 | A failed trial rolls back by itself; recovery is another OTA round | done | `boot/boot_trial.c`, `boot/boot_swap.c` | `test/unit/boot/test_boot_main.c: test_an_unconfirmed_trial_ends_at_the_next_reset_and_never_runs_again`; `test/unit/boot/test_boot_swap.c: test_a_failed_trial_swaps_back_and_boots_a`; `test/unit/boot/test_boot_swap.c: test_an_image_refused_after_the_swap_swaps_back` |
| 32 | An anti-rollback floor, advanced at confirm, never lowered | done | `boot/boot_image.c` (`tfw_boot_rollback_permit`), `boot/boot_trial.c` | `test/unit/boot/test_boot_trial.c: test_settle_advances_the_floor_to_the_confirmed_version`; `test/unit/boot/test_boot_trial.c: test_settle_never_lowers_the_floor`; `test/unit/boot/test_boot_main.c: test_an_image_under_the_floor_is_refused` |
| 33 | A status code for the wrong OTA state | done | `include/tfw/status.h` (`TFW_ERR_BAD_STATE`) | `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestE2EOTARefusesAnUnsettledConfirm`; `test/unit/test_esp_ota.c: test_confirm_off_trial_is_bad_state` |
| 34 | `OTA_INFO`, `OTA_ACTIVATE`, `OTA_CONFIRM` are 0x6C to 0x6E; `OTA_INFO` is serial only, and row 43 admits `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP | done | `src/core/ota_ctl.c`, `src/core/ota_activate.c` | `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestFirmwareOTAInfo`; `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestFirmwareOTAActivate`; `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestFirmwareOTAConfirm`; `sdk/go/cmd/tfwctl/e2e_ethernet_test.go: TestEthernetDeviceAdmitsOTAControlButNotAuthOverTCP` |
| 35 | A block that cannot be verified fails closed | done | `boot/boot_stage.c`, `src/core/ota_stage.c` | `test/unit/boot/test_boot_stage.c: test_a_bad_hash_copies_nothing`; `test/unit/boot/test_boot_stage.c: test_a_wrong_board_id_copies_nothing` |
| 36 | The store `MARK` cleared at fallback | done | `boot/boot_stage.c` | `test/unit/boot/test_boot_stage.c: test_a_fallback_clears_the_mark_and_the_next_reset_takes_nothing`; `test/unit/boot/test_boot_swap.c: test_a_failed_trial_that_falls_back_forgets_its_mark` |
| 37 | ATmega2560 store and soft rows shed OTA before verification | done | `mk/boot.mk` (`BOOT_SUPPORTED` has one soft 2560 row, `atmega2560:soft:soft:p256-soft:0:0`) | `scripts/test_boot_shed_ota.py: BootShedOta.test_ota_and_the_store_are_refused_on_the_soft_tier`; `scripts/test_boot_shed_ota.py: BootShedOta.test_the_default_soft_row_is_the_base_row` |
| 38 | `tfwctl ota-stage` over `(*Device).StageImage`, and `tfwctl ota-status` | done | `sdk/go/ota.go` | `sdk/go/cmd/tfwctl/ota_stage_test.go: TestOTAStageSendsTheImageInChunksAndPrintsTheFinalState`; `sdk/go/cmd/tfwctl/ota_stage_test.go: TestOTAStatusPrintsEachState`; `sdk/go/cmd/tfwctl/e2e_ota_resume_test.go: TestE2EOTAStageResumesAfterALostFrame` |
| 39 | This project and `sdk/go` hold no private key; the host sends the signature it is given | done | `sdk/go/ota.go` | `sdk/go/cmd/tfwctl/ota_stage_test.go: TestOTAActivateAndConfirmSendTheAuthorizationFirst` |
| 40 | `make image-tbs` and `make image-seal` seal an AVR image for its board | done | `tools/image-seal/` | `test/unit/test_image_seal.c: test_the_span_is_the_wire_vector_for_this_board` |
| 41 | `tfwsim --boot-key` runs the real tfw-boot through the round (#52) | done | `boot/boot_trial.c`, `boot/boot_stage.c` | `sdk/go/cmd/tfwctl/e2e_ota_round_test.go: TestE2EOTARoundBootsTheActivatedImageOnTrial`; `sdk/go/cmd/tfwctl/e2e_ota_round_test.go: TestE2EOTARoundUnconfirmedTrialEndsAtTheNextReset`; `sdk/go/cmd/tfwctl/e2e_ota_round_test.go: TestE2EOTARoundImageBelowTheFloorIsNotTaken` |
| 42 | A TCP session's authorization ends with its connection | done | `src/proto/link_eth.c`, `src/core/ota_auth.c` | `test/unit/test_ota_hold_link.c: test_an_ota_auth_over_ethernet_holds_nothing_past_its_connection`; `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestE2EOTAAuthSessionEndsWithItsConnection` |
| 43 | `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP | done | `src/proto/link_eth.h` admits `OTA_AUTH` (0x6F), `OTA_ACTIVATE` (0x6D) and `OTA_CONFIRM` (0x6E); `src/proto/transport.c` drops the hold at every new connection (`tfw_link_new_conn`, `src/proto/link_eth.c`, `src/hal/cortex-m/stm32h5/hal_eth_wire.c`) | `test/unit/test_link_eth.c: test_ethernet_admits_the_enrolment_attestation_and_ota_commands_and_nothing_else`; `test/unit/test_ota_hold_link.c: test_ota_auth_then_activate_over_ethernet_marks_the_image`; `test/unit/test_ota_hold_link.c: test_an_ota_auth_holds_nothing_past_255_reconnects`; `test/unit/test_h5_eth_wire.c: test_new_conn_answers_serial_then_open_then_drop_and_reopen`; `sdk/go/cmd/tfwctl/e2e_ota_test.go: TestE2EOTAControlOverTCPNeedsASessionOfItsOwn` |
| 44 | ESP32: layer 0 verifies the activate authorization at the trial boot and boots the previous slot when refused | done | `boot/hal/esp32/boot_l0.c` | `test/unit/boot/test_boot_l0_esp32_mutate.c: test_a_trial_not_authorized_falls_back`; `test/unit/boot/test_boot_l0_esp32_mutate.c: test_a_trial_slot_with_its_authorization_is_loaded` |
| 45 | ESP32: an unconfirmed trial rolls back at 60 s | done | `src/hal/esp32/hal_ota.c` | `test/unit/test_esp_ota.c: test_a_confirm_does_not_stop_the_deadline_reset`; `test/unit/test_esp_ota.c: test_no_confirm_at_the_deadline_resets_into_the_rollback` |
| 46 | ESP32: ESP-IDF's anti-rollback; which releases advance the eFuse floor | partial | the software floor runs on every ESP32 target: a two-copy record in `tfw_floor`, checked by layer 0 at boot and by the application at `OTA_ACTIVATE` (`boot/hal/esp32/l0_floor.c`, `src/hal/esp32/hal_ota.c`), raised only by layer 0 after a verified confirm (`boot/hal/esp32/l0_floor_store.c`, `settle_trial` in `boot/hal/esp32/boot_l0.c`); ESP-IDF's eFuse anti-rollback on the esp32c3 QEMU machine only, where `TFW_L0_FUSE_FLOOR` is on (`mk/arch/esp32-targets.mk`), off by default; the eFuse release policy is decided: only a release marked as closing a security hole raises it, through `ESP_SECURE_VERSION`, and no board's eFuse floor advances before the first v1 release candidate (remaining 7) | `make esp32-qemu-test`; `test/integration/esp32/qemu_test.py: floor_rounds` (#52: on the esp32, outside `ESP_ANTI_ROLLBACK_TARGETS`, layer 0's `tfw_floor` record holds floor 2 with no eFuse: release 1 refused at `OTA_ACTIVATE`, release 1 written to ota_0 by hand not booted, release 3's unconfirmed trial leaves floor 2) |
| 47 | Every board reflashed with an image that carries its board id | partial | the 2560 and the ESP32-P4 done; the Nano not | none: bench records (remaining 8) |
| 48 | Seams: go-trusted-platform `device-ota`, go-xkms reference values, go-quicbaas image store, qrdb `ota.activate`/`ota.confirm`, go-xkms signer and provisioning row | not started | other projects ([architecture.md](architecture.md#seams), "Seams") | none in this repository (remaining 9) |
| 49 | ESP32-P4: the trial, confirm and roll back rows need the operator session (#563, #618). `CRYPTO=soft` and `CRYPTO=none` link none, so the rows are not applicable there; the board's `hmac-p256` tier links it | done | `src/hal/esp32/hal_ota.c`, `boards/esp32p4-poe/profile.mk` (`BOARD_FEATURES_ON += AUTH_SESSION`) | none on the board: its row list (`sdk/go/cmd/tfwctl/e2e_rows_test.go`) is that of the `CRYPTO=none` image, on which `TestFirmwareOTAActivate` and `TestFirmwareOTAConfirm` do not run; the run by hand is recorded in `docs/boards/esp32p4-poe.md` |
| 50 | The manifest's signature is hybrid where our own code checks it, and classical where the checker verifies nothing more; the release record names the class ([ADR](adr-ota-image-format-and-trust.md), decision 3, "Signature class per board") | in progress | every image links `src/core/suit_sig_classical.c`, which reads one ES256 block; the reader of both, `src/core/suit_sig_hybrid.c`, is linked by no image; `make image-seal` records the class of each signature (`tools/image-seal/classes.c`) | host: `test/unit/test_suit_hybrid.c`, `test/unit/test_image_seal_classes.c` (remaining 11) |

### Open and met items 1 to 14

The table above numbers its rows 1 to 50. This is a second list, of the row's
open and met items, cited as "item n". Items 3, 4, 6, 7, 8 and 11 are met on
main, each with where; every other item is unmet (the table above).

1. The ATmega328P store row fits its boot section. Decided (option (a)): the 328P's tfw-boot keeps signature verification and
   activation and drops the `PREV` restore and the confirm, so a failed
   activation is recovered by reflash; rollback stays on the 2560 and 32U4
   rows where it fits. The row links `boot_swap_none.c` in place of
   `boot_prev.c` (`BOOT_PREV ?= 0` in the 328P's `profile.mk`). That row overflows its
   4096-byte boot section (the part's largest `BOOTSZ`) while the base row
   fits (`make bootloader-candidate`). It is not in `BOOT_SUPPORTED`; the
   open work is in #618
   ([architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)).
2. The ATmega32U4: the same, with its stager fitting the budget. The
   controller is named in the build (`ETH_CHIP ?= w5100` in
   `boards/atmega32u4/profile.mk`), and `board.c` flags D4, D10, the ICSP
   pins 14 to 16 and D17 `TFW_PIN_ETH`. `ETH` stays 0 by default
   (`mk/firmware.mk`). `make firmware BOARD=atmega32u4 ETH=1` does not fit
   its 14 336-byte budget, with or without the stager (`OTA_STAGE=0`). The
   restore from `PREV` is not on a `BOOT_SUPPORTED` row: its candidate,
   `atmega32u4:atecc608a:atecc608a:atecc608a:0:1`, overflows the 4 096-byte
   section ([below](#the-32u4-measured),
   [architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)),
   `BOOTSZ` is at its maximum, and the same decision keeps the 32U4's
   rollback only where it fits. While the row does not fit, the 32U4 boot is
   the `:0:0` row.
3. The ATmega2560 application's size with the manifest check, measured on the
   CI image. Met: ["The manifest check on the ATmega2560"](#the-manifest-check-on-the-atmega2560)
   below.
4. No manifest check on the 328P and 32U4 (option (a), as item 1). Met:
   both applications link `ota_manifest_none.c`, and `make` refuses
   `OTA_MANIFEST=1` on `BOARD=atmega328p` and `BOARD=atmega32u4`
   (`mk/firmware.mk`; `scripts/test_manifest_refused.py`).
5. The manifest check on the soft tier, with a home for its verification key
   ([architecture.md](architecture.md#open-questions-for-the-owner), "Open
   questions for the owner", question 2).
6. `OTA_AUTH`, `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP, the authorization
   ending with its connection (ADR open question 8). Met: the three are admitted
   over TCP (`tfw_link_eth_allows`, `src/proto/link_eth.h`), and the transport
   drops the authorization when a frame comes on another connection
   (`tfw_link_new_conn`; `test/unit/test_ota_hold_link.c`,
   `TestE2EOTAAuthSessionEndsWithItsConnection`,
   `TestE2EOTAControlOverTCPNeedsASessionOfItsOwn`).
7. One update path per image on the ATmega2560. Met:
   `make bootloader` refuses a build with both `BOOT_OTA=1` and
   `BOOT_STORE=1` (`mk/boot.mk`; [architecture.md](architecture.md), "The
   2560 with OTA and the store").
8. No stale `MARK` after a UART update. Met by one update path
   per image: no row links both a boot session and the store. A future row
   that does takes option 3, the boot taking a staged image only when the
   platform block says the application staged one.
9. Every bench board reflashed with an image whose trailer carries its board id.
10. The provisioning seam: `tfwprov` writes go-xkms's exported key into the
    element's slot, and the SPEC mirrors go-xkms's row.
11. The tfw-boot A/B on the generic Cortex-M port (mps2-an505), its slot
    geometry as boot-HAL data. Met: `boot/boot_swap.c` under QEMU, the
    geometry in `boot/hal/cortex-m/boot_slots.h` (the table above).
12. The Cortex-M33 under TF-M: `0x68`–`0x6E` mapped onto PSA Firmware Update
    and checked in our update partition ([plan 1692](../plans/1692.md)). The
    session for `0x68`–`0x6E` is written and host-tested
    (`src/tz/ota_fwu_psa.c`); no image links it, and the partition and its
    non-secure client, with the trial's deadline, are not written.
13. The i.MX 95 M7 under AHAB (with #15). The check of the trailer, the
    manifest and the floor is written (`tfw_imx95_ota_gate`,
    `src/core/ota_gate_imx95.c`); the staging it runs behind and the AHAB
    container are not.
14. The ESP32-P4 eFuse anti-rollback on the board
    ([architecture.md](architecture.md#open-questions-for-the-owner), "Open
    questions for the owner", question 4). The software
    floor in `tfw_floor` runs on both ESP32 boards without it
    ([architecture.md](architecture.md#where-the-anti-rollback-floor-lives),
    "Where the anti-rollback floor lives"); the fuse-backed floor stays behind
    `TFW_L0_FUSE_FLOOR`, off by default, and no fuse is burnt on any board before the first v1
    release candidate.

### Remaining work

1. ATmega328P store row: make it fit its 4 KB boot section or decide its activation (#618); touches `boot/`, `boards/atmega328p/profile.mk`; proved by `make bootloader-check`.
2. ATmega32U4 restore from `PREV` on a supported row and under simavr; touches `boot/boot_prev.c`, `test/integration/simavr/boot_harness_prev.c`; proved by `make integration-test-boot-prev BOARD=atmega32u4` (not in `integration-test-boot` or CI, mk/boot.mk) and the supported-row size check; needs the core to shrink by 1 710 B ([below](#the-32u4-measured)) or a decision (#618).
3. ATmega32U4 `ETH=1` stager: 18 626 / 14 336, 4 290 B over ([below](#the-32u4-measured)); a core shrink or a decision (#618) before it is a supported image.
4. Manifest check on the soft tier: in `tfw-boot` on the Cortex-M boards, under the image key it links ([plan 1807](../plans/1807.md), slices 6 and 8); the ATmega2560's soft row takes no update and checks none.
5. Cortex-M33 under TF-M (#1692): the staging and install session is written and host-tested (row 11). Left: an image that links it, our update partition in the secure world, which holds the authorization, trailer and manifest checks, the trial, `OTA_CONFIRM` and `OTA_INFO`; the slices are in [plan 1692](../plans/1692.md).
6. i.MX 95 M7 under AHAB, the trailer beside the container signature: an image that stages and links `src/core/ota_gate_imx95.c`, and the AHAB container; with #15 and trusted-imx95.
7. ESP32-P4 eFuse anti-rollback on the board, with `ESP_SECURE_VERSION` as its number: hardware, with no fuse burn on any board until the first v1 release candidate, after a fuse simulation tier. The board's floor is the software record in `tfw_floor` before it (row 46); the fuse-backed floor is behind `TFW_L0_FUSE_FLOOR`, off by default. The fuse simulation tier: `test/mock/esp32/efuse_sim.c` holds the fuse rules on the host behind ESP-IDF's eFuse calls (write-once bits that only OR in, a unary secure version, a burn past a field's width or behind its write-disable bit refused, a refused burn changes nothing: `test/unit/test_efuse_sim.c`); `src/hal/esp32/prov_uds.c` burns the UDS once over it and refuses the second burn (`test/unit/test_efuse_sim_uds.c: test_a_second_burn_is_refused_and_the_first_uds_stays`); `tfw_l0_fuse_floor_read` with `TFW_L0_FUSE_FLOOR=1` follows the simulated secure version and never goes back (`test/unit/boot/test_boot_hal_esp32_mutate.c: test_the_fuse_floor_advances_and_never_goes_back`, built as `test_boot_hal_esp32_fuse`). No fuse is burnt on a board before the v1 release candidate.
8. Bench reflash of every board with a board-id image (the Nano waits on the ISP cabling question); hardware.
9. The seams in go-trusted-platform, go-quicbaas, qrdb and go-xkms, and `tfwprov` placing go-xkms's key once its row lands; other projects.
10. The W5500 on a real network; hardware.
11. The hybrid manifest signature ([plan 1807](../plans/1807.md), #1807): the second authentication block in `tools/suit-emit/`, the post-quantum algorithm as a board value that selects `src/core/suit_sig_hybrid.c`, and the verifier behind `tfw_crypto_verify_image_pq`; proved by hybrid envelopes in `test/unit/test_suit_hybrid.c`. Only the last slice, which makes the product boards hybrid by default, waits for go-xkms rows `pq-hash-based` (go-xkms #3514) and `ota-image-keys`.

### `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP

Both are admitted over TCP, beside the four staging ids
`0x68`–`0x6B` of the ADR's decision 8.

- **What the allow-list says.** `tfw_link_eth_allows` (`src/proto/link_eth.h`)
  admits, over TCP, `CAPS`, `APP_INFO`, the three attestation reads, the
  staging ids `OTA_BEGIN` to `OTA_STATUS` (0x68 to 0x6B), `OTA_ACTIVATE`
  (0x6D), `OTA_CONFIRM` (0x6E) and `OTA_AUTH` (0x6F). Device control and
  provisioning stay on serial.
- **A session per connection.** The authorization `OTA_AUTH` holds ends with
  its connection (the ADR's open question 8). The
  transport asks the link, once per frame, whether the frame came on another
  connection than the last (`tfw_link_new_conn`, `include/tfw/link.h`); if so
  it drops the hold and the session before the allow-list check. The links
  latch every TCP open, so a peer that redials any number of times without a
  frame never comes back on the connection an authorization was given on.
- **An admitted TCP frame ends a serial session.** The serial link and a TCP
  connection are two connections, so any admitted TCP frame, such as a
  periodic `OTA_STATUS` poll, drops what an operator's `OTA_AUTH` holds on
  serial; the operator authorizes again. A TCP open with no frame on it does
  not.
- **What is unchanged.** No command id and no status code changes. tfw-boot
  gains no byte, because it reads the same request record whichever link
  wrote it.

### What the simavr harness lacks for the 328P and 32U4

`boot_harness.c`'s `prev` mode is written: an unconfirmed trial restores `PREV`,
a refused pending image restores it, and a corrupt `PREV` halts. The harness
takes these from the board profile it is built with:

- **The run.** `make integration-test-boot-prev BOARD=<board>` runs the `prev`
  row for the board named. It refuses, before building, a board with no `PREV`
  in a store (`BOOT_AB=1`, no `OTA_STORE`, or `BOOT_PREV=0`, which is the 328P's
  by option (a), [architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52): no boot-time rollback there). It is not in `ci`.
  `scripts/test_boot_prev_target.py` pins it.
- **The store's chip select.** `attach_store` listens on `TFW_OTA_STORE_CS_IO`
  (`boot_harness_io.h`): PH5 on the 2560, PB0 on the 328P, PB4 on the 32U4.
- **The UART.** The harness listens on `TFW_UART_N` and paces on that USART's
  `UCSRnA`: USART0 at 0xC0 on the 2560 and the 328P, USART1 at 0xC8 on the 32U4.

`test/unit/boot/test_boot_harness_io.c`, built under each of the three profiles,
pins the select and the UART.

One thing is left, on the 32U4 (the 328P keeps no restore, so its row has no
`prev` run; its store row, without the restore, is not in `BOOT_SUPPORTED`:
`make bootloader-candidate` (avr-gcc 14.2.0) finds it overflows its
4 096-byte boot section (the part's largest `BOOTSZ`) by 1 484 bytes, while the
base row fits at 3 698 / 4 096; the open work is in #618):

1. **No tfw-boot to load.** The 32U4's `BOOT_STORE=1` row is not in
   `BOOT_SUPPORTED`, because its boot image does not fit: it is 1 710 bytes
   over the 4 096-byte section, measured with `make bootloader-candidate`,
   avr-gcc 14.2.0 ([architecture.md](architecture.md); the breakdown is
   [below](#the-32u4-measured)).
   The row stays out of `BOOT_SUPPORTED`, and `integration-test-boot-prev`
   stays stopped at the boot budget gate. The CI image measures a
   candidate row, without adding it, with

   ```sh
   make bootloader-candidate BOOT_CANDIDATE=atmega32u4:atecc608a:atecc608a:atecc608a:0:1
   ```

   It prints the image against the 4 096-byte section, or ld's overflow and
   `boot-core-size`, and exits 0 only when the row fits.
   `scripts/test_boot_candidate_target.py` pins its arguments. A row that fits
   joins `BOOT_SUPPORTED` once `make bootloader-check` passes it; one that does
   not is recorded with its number and stays out. Until then
   `integration-test-boot-prev` stops at the boot budget gate.

The restore logic itself is covered on the host by
`test/unit/boot/test_boot_prev.c` (328P profile).

### The 32U4 measured

Both 32U4 OTA images, measured with avr-gcc 14.2.0 and the
tree's own flags (`-Os -flto -ffunction-sections -fdata-sections`,
`--gc-sections --relax`, and for tfw-boot `-mcall-prologues -mstrict-X
-fno-tree-scev-cprop`, `mk/arch/avr.mk`). Neither fits, and neither is cut to fit: no check is
dropped or weakened to save bytes.

| Image | Command | Flash | RAM | Result |
|---|---|---|---|---|
| application, `ETH=0` (default) | `make firmware BOARD=atmega32u4` | 12 974 / 14 336 | 780 / 1 280 | fits |
| application, `ETH=1`, no stager | `make firmware BOARD=atmega32u4 ETH=1 OTA_STAGE=0` | 15 150 / 14 336 | 807 / 1 280 | 814 B over |
| application, `ETH=1`, the stager (`OTA_STAGE` follows `ETH` with `OTA_STORE=spi_nor`) | `make firmware BOARD=atmega32u4 ETH=1` | 18 626 / 14 336 | 921 / 1 280 | 4 290 B over |
| tfw-boot, row `:0:1` with the `PREV` restore | `make bootloader-candidate BOOT_CANDIDATE=atmega32u4:atecc608a:atecc608a:atecc608a:0:1` | ld: `text` overflowed by 1 710 B; core 5 972 / 4 096 | 639 | 1 710 B over |

The W5100 driver and the network stack alone take the application 814 bytes
past its line; the stager adds 3 476 more.

**The boot overrun.** The `:0:1` core (`measure/core.elf` of the candidate
build) is 5 860 bytes of text and 112 of initialised data, against the `:0:0`
row's 3 700. Its ten largest symbols (`avr-nm --size-sort -S`, text):

| Symbol | Bytes | What it holds |
|---|---|---|
| `main` | 2 080 | the boot flow (`boot/boot_main.c`) with the callees LTO inlined into it |
| `tfw_boot_evaluate` | 504 | the gate (`boot/boot_policy.c`): trailer, binding, rollback floor, measure, verify |
| `copy_page` | 354 | one application page from the store (`boot/boot_stage.c`) |
| `tfw_atecc_exec.part.0` | 328 | the ATECC608A command exchange |
| `tfw_boot_measure_from.constprop.0` | 316 | the image hash through the element |
| `tfw_boot_trailer_parse` | 214 | magic, layout, length bound, version |
| `tfw_hal_i2c_xfer` | 200 | the element's I2C link |
| `tfw_atecc_wake` | 150 | the element's wake |
| `tfw_boot_floor_read.part.0` | 138 | the rollback floor read |
| `copy` | 126 | the page loop, body first and the trailer page last (`boot/boot_stage.c`) |

The tree already builds tfw-boot with every size flag above, so no flag
change recovers 1 710 bytes, 42 % of the section; BOOTSZ is at its 4 096
maximum. Every listed symbol is a check or the copy the restore needs. The
row stays out of `BOOT_SUPPORTED`, requirement 9 stays partial, and the
32U4's rollback is open work in #618: a core shrink of 1 710 bytes, or
a decision as the 328P's (option (a)).

### The split gate, measured per row

The split gate (the [ADR](adr-ota-image-format-and-trust.md), decision 3,
"Where it is checked") lets the application check the manifest fields at `OTA_ACTIVATE` on a row where boot
cannot fit them. tfw-boot keeps the P-256 verify over image and trailer on every
row, and the soft row keeps the full gate in boot. The split gate asks for each
row's byte split before any code is written. This is that measurement.

**What "the field checks" are on AVR.** tfw-boot on AVR parses no SUIT
envelope; the application's manifest reader does (`src/core/suit.c`). The field
checks in boot are the trailer's own fields, in `boot/boot_image.c`:

- envelope: magic and layout version, in `tfw_boot_trailer_parse`;
- sequence: `image_version` not 0, in `tfw_boot_trailer_parse`;
- board id and image flags: `tfw_boot_binding_permit`;
- anti-rollback: `tfw_boot_rollback_permit` against the floor.

They run in `tfw_boot_evaluate_at` (`boot/boot_policy.c`) on every row, and again
in `boot/boot_stage.c` on the `BOOT_STORE=1` rows. The `image_len` bound in
`tfw_boot_trailer_parse` is not a field check: the measurement and the verify
depend on it, so it stays in boot on every row. Each check is a byte or
32-bit compare and a branch. With LTO they are inlined into their callers, so
the linked ELF has no symbol of their own.

**How each number was got.** "rec." is a figure recorded in the tree or
measured, with its source. The field-check column is measured
with avr-gcc 14.2.0: the sum of the `avr-nm --size-sort -S` sizes of
`tfw_boot_binding_permit` (30), `tfw_boot_rollback_permit` (32) and
`tfw_boot_trailer_parse` (238; 242 on the soft row) from each row's
`make bootloader-budget` build, the command after the table. That is 300 B per
call site (304 on the soft row), times the number of call sites. It is an upper
bound: `tfw_boot_trailer_parse` also holds the `image_len` bound, which stays
in boot, and inlining removes the call overhead. The verify-only and headroom
columns are the full-gate figure less that bound, so they are bounds too. The
application column is an estimate, "est.": `bootloader-budget` does not
measure the application.

| Row (`BOARD:TIER:MEASURE:SIG:OTA:STORE`) | Boot, full gate | Field checks in boot | Boot, verify only | Headroom vs BOOTSZ, verify only | Application: field checks at `OTA_ACTIVATE`, headroom vs `TFW_FLASH_BUDGET` | Gate |
|---|---|---|---|---|---|---|
| `atmega328p:atecc608a:atecc608a:atecc608a:0:0` | 3 698 / 4 096, rec. (`make bootloader`, avr-gcc 14.2.0) | ≤ 300, rec. (avr-gcc 14.2.0), one call site | ≥ 3 398 | ≤ 698 | no OTA in boot, nothing to stage: n/a | full, fits |
| `atmega32u4:atecc608a:atecc608a:atecc608a:0:0` | 3 700 / 4 096, rec. (as above) | ≤ 300, rec. (avr-gcc 14.2.0) | ≥ 3 400 | ≤ 696 | n/a, as the 328P | full, fits |
| `atmega2560:atecc608a:atecc608a:atecc608a:0:0` | 3 756 / 8 192, rec. (as above) | ≤ 300, rec. (avr-gcc 14.2.0) | ≥ 3 456 | ≤ 4 736 | n/a | full, fits |
| `atmega2560:atecc608a:atecc608a:atecc608a:1:0` | 8 138 / 8 192, rec. (as above) | ≤ 300, rec. (avr-gcc 14.2.0) | ≥ 7 838 | ≤ 354 | ≤ 100, est.; app 29 522 / 65 536 with the manifest check, rec. ([below](#the-manifest-check-on-the-atmega2560)) | full, fits |
| `atmega2560:atecc608a:atecc608a:atecc608a:0:1` | 7 056 / 8 192, rec. (as above) | ≤ 600, rec. (avr-gcc 14.2.0), two call sites | ≥ 6 456 | ≤ 1 736 | ≤ 100, est.; app as above | full, fits |
| `atmega2560:soft:soft:p256-soft:0:0` | 8 164 / 8 192, rec. (as above) | ≤ 304, rec. (avr-gcc 14.2.0) | not built: the soft row keeps the full gate | 28 with the full gate, rec. | n/a | full, by the split gate |
| `mps2-an505:soft:soft:p256-soft:0:0` | 6 956 / 32 768, rec. (`make bootloader-check`, arm-none-eabi-gcc 14.2.1); ram 324 / 32 768 | not measured | not built: soft row | 25 812 with the full gate, rec. | n/a | full, by the split gate |
| `atmega328p:atecc608a:atecc608a:atecc608a:0:1` (measured with the `PREV` restore, `BOOT_PREV=1`; the row links no restore, is not in `BOOT_SUPPORTED`, and measured 1 484 bytes over without it) | 5 816 / 4 096: 1 720 over, rec. (`make bootloader-candidate`, avr-gcc 14.2.0) | ≤ 600, rec. (avr-gcc 14.2.0, the `-noprev` build), two call sites | ≥ 5 216 | ≥ 1 120 over | ≤ 100, est.; app 23 072 / 28 672 with `ETH=1` and the stager, rec. (`make firmware BOARD=atmega328p ETH=1`) | does not fit either way |
| `atmega32u4:atecc608a:atecc608a:atecc608a:0:1` (candidate) | 5 806 / 4 096: 1 710 over, rec. (as above) | ≤ 600, rec. (avr-gcc 14.2.0), two call sites | ≥ 5 206 | ≥ 1 110 over | ≤ 100, est.; app with `ETH=1` and the stager 18 626 / 14 336, 4 290 over, rec. (`make firmware BOARD=atmega32u4 ETH=1`) | does not fit either way; not in `BOOT_SUPPORTED` |

The table leaves out the supported Cortex-M rows other than the `mps2-an505`
base row.

**The result.** No row needs the split:

- Every `BOOT_SUPPORTED` row fits with the full gate: `make bootloader-check`
  fails on one that does not.
- The two rows that do not fit, the 328P and 32U4 store rows with the restore,
  are 1 720 and 1 710 bytes over (the 328P links no restore, option
  (a)), and the 328P store row without it is 1 484 bytes
  over. Moving the field checks out recovers 600 bytes at
  most, measured (two call sites of 300), so both stay more than 1 100 bytes
  over, and the 328P store row without the restore about 900.

So no row splits, and no code implements the split. The split gate
gives the 4 KB parts about a third of what they lack, at most. Restoring from
`PREV` on those parts needs a different answer (#618).

A split would also leave boot unable to refuse a downgrade on its own. Without
the floor check in boot, an image that reached `MARK` without going through
`OTA_ACTIVATE`, written by the application to the store, is installed whatever
its version, provided its signature verifies. If a later row ever needs the
split, that trade-off is decided with the numbers.

**Exact numbers, on the CI image.** For each row, set its six fields and run:

```sh
make bootloader-budget BOARD=<b> BOOT_TIER=<t> BOOT_MEASURE=<m> BOOT_SIG=<g> BOOT_OTA=<o> BOOT_STORE=<s>
avr-nm --size-sort -S build/<b>/boot/<t>-<m>-<g>-ota<o>-store<s>/measure/boot_boot_image.c.o
```

`bootloader-budget` compiles `boot/boot_image.c` without LTO and with
`-ffunction-sections`. `avr-nm` then prints `tfw_boot_binding_permit`,
`tfw_boot_rollback_permit` and `tfw_boot_trailer_parse` at their own sizes,
which bound the inlined cost from above. The 328P store row builds into
`ota0-store1-noprev`. The full-gate column comes from the size check of
`make bootloader` with the same fields, and for the two candidates from
`make bootloader-candidate BOOT_CANDIDATE=<row>`. The application column can be
measured only where checks exist at `OTA_ACTIVATE`: it is the difference in
`make firmware BOARD=<b> ETH=1` (`size-check`) without and with them. The
2560's element tier has them (`src/core/ota_manifest.c`), and `OTA_MANIFEST=0`
builds it without. That difference is the whole manifest check with its
[reader](#the-manifest-check-on-the-atmega2560), not the field checks alone, so
the "est." figures stand.

## Files

| File | Role |
|---|---|
| `src/core/ota_stage.c`, `src/core/ota_stage.h` | Application stager: `OTA_BEGIN`, `OTA_DATA`, `OTA_END`, `OTA_STATUS` into the external store's `STAGE` area; checks the trailer, board id and SHA-256 at `OTA_END`; `OTA_ACTIVATE` writes `MARK` (`tfw_stage_activate`) |
| `src/core/ota_manifest.c`, `src/core/ota_manifest_none.c` | `OTA_ACTIVATE`'s manifest check: reads the envelope after the staged image and holds it to the staged trailer through `tfw_suit_gate`. The stub, which answers `TFW_OK`, on every stager that does not link the reader |
| `src/core/ota_gate_imx95.c` | The i.MX 95 M7's gate behind that check (`BOARD_OTA_GATE_SRCS`, `TFW_OTA_INSTALL_GATE`): the trailer and its signature, the board id, the manifest and the floor, on a board with no tfw-boot. No image links it yet |
| `src/core/ota_gate_trailer.c` | The install gate the i.MX 95 M7 and the TF-M session share: the trailer's signature, the board id, the floor and the manifest |
| `src/tz/ota_fwu_psa.c`, `src/tz/ota_fwu_record.c`, `src/tz/mcuboot_image.c` | The staging commands, `OTA_ACTIVATE`, `OTA_CONFIRM` and `OTA_INFO` over PSA Firmware Update, for a board under TF-M; the record of the last update they report from after a reset; and the read of MCUboot's image header the trailer is held to. No image links them yet |
| `src/core/ota_activate.c` | `OTA_ACTIVATE`, on every stager over an external store |
| `src/core/ota_auth.c` | `OTA_AUTH`: holds the authorization for the next command only, an activate or a confirm. On every stager, and on every image for a two-slot tfw-boot (`BOOT_AB=1`), with or without the stager |
| `src/core/ota_ctl.c` | `OTA_INFO` and `OTA_CONFIRM`, on every image for a two-slot tfw-boot (`BOOT_AB=1`), with or without the stager; `ota_floor_auto.c` beside it reads the floor from `ota_floor_atecc.c` or `ota_floor_eeprom.c` by the tier in tfw-boot's handoff, and a board with no element tier links `ota_floor_eeprom.c` alone |
| `src/core/ota_prev.c`, `src/core/ota_prev_none.c` | `OTA_BEGIN`'s backup of the running image into the store's `PREV`; the stub where the board falls back to its other slot (`BOOT_AB=1`) or keeps no backup (`OTA_NO_PREV := 1`, the 328P) |
| `src/core/ota_trial.c`, `src/core/ota_trial_none.c` | The trial boot in the application: the watchdog, armed and petted, and the confirm deadline; the stub where nothing runs a trial |
| `src/core/ota_stage_none.c` | Linked instead where no stager is built: a no-op `tfw_stage_init`, which `main.c` calls on every image, and a `tfw_stage_marked` that finds no staged image, for `OTA_INFO` |
| `src/hal/esp32/hal_ota.c` | The ESP32's stager and `OTA_INFO` on ESP-IDF's `esp_ota` (#48): the inactive app slot, ESP-IDF's image check at `OTA_END`, `OTA_ACTIVATE` writing the activate authorization to `tfw_auth` and setting the boot partition, `OTA_CONFIRM` writing the confirm request to `tfw_auth`; it marks no image valid and raises no floor: layer 0 verifies both at the next reset ([api.md](api.md), "ESP32") |
| `src/store/spi_nor.c`, `src/store/mem.c` | The store driver the board's `OTA_STORE` names: a SPI NOR part, or memory that a reset leaves alone (`mem`, the MPS2 boards) |
| `src/core/commands.def` | The four staging `TFW_CMD_ENTRY` rows, under `TFW_FEATURE_OTA_STAGE`; `OTA_INFO` under `TFW_FEATURE_OTA_INFO`, `OTA_ACTIVATE` under `TFW_FEATURE_OTA_ACTIVATE`, `OTA_CONFIRM` under `TFW_FEATURE_OTA_CTL`, `OTA_AUTH` under either of those two |
| `src/proto/link_eth.c`, `src/proto/link_eth.h` | `tfw_link_admits` over `tfw_link_eth_allows`: the four staging ids, `OTA_ACTIVATE`, `OTA_CONFIRM` and `OTA_AUTH` are on the Ethernet allow-list |
| `boot/boot_stage.c`, `boot/boot_stage_none.c` | tfw-boot reads `MARK`, checks the staged image again and copies it into the destination slot; the stub where `BOOT_STORE=0` |
| `boot/boot_swap.c`, `boot/boot_swap_none.c` | The A/B swap-move and its EEPROM journal, on the 2560 and the MPS2 `:ab` rows; the stub on every other row but a one-slot store row with `BOOT_PREV=1`, which links `boot/boot_prev.c` |
| `boot/boot_trial.c` | The one trial: `PENDING`, `TRIAL`, `CONFIRMED`, `FAILED`, and the floor at settle |
| `test/model/spi_nor_model.c` | NOR part model on the mock's SPI bus, shared by the unit tests, `tfwsim` and the simavr harness |
| `tools/image-seal/` | The build's sealer for tfw-boot rows, built per board: emits trailer v1's 48-byte signed span (board id from the board's profile) for go-xkms to sign, then wraps the signature into the trailer and writes the stream `tfwctl ota-stage` sends and the region tfw-boot's serial session writes. On a board that checks the manifest the stream carries `make suit-envelope`'s envelope after the image, a u16 length first. `classes.c` writes the signature class record beside the stream, read from the stream itself. Encodes and reads back through `boot/boot_image.c`; holds no key |
| `sdk/go/ota.go` | `OTABegin`, `OTAData`, `OTAEnd`, `OTAStatus`, `StageImage`; `OTAInfo`, `OTAAuth`, `OTAActivate`, `OTAConfirm`; `Activate` and `Confirm`, which send the authorization first |

## Gating by object list

No `#if` outside the four allowed places selects any of this.

- **Application** (`mk/firmware.mk`). `OTA_STAGE` defaults to `1` where the
  architecture names `ARCH_OTA_SRCS`, to `ETH` where the board's `profile.mk`
  names an `OTA_STORE`, and to `0` otherwise. With `OTA_STAGE=1` the build
  links `ota_stage.c`, the store driver, `sha256.c` and, for a store on a bus,
  `hal_bus.c`, and passes `-DTFW_FEATURE_OTA_STAGE=1`, which
  `commands.def` and the store's pin flag in `include/tfw/board.h` read, and
  `-DTFW_FEATURE_OTA_ACTIVATE=1`. Every stager links
  `ota_activate.c`, `ota_auth.c`, `ota_prev.c` or `ota_prev_none.c` and, where
  the board links the SUIT reader (`OTA_MANIFEST := 1` with `CRYPTO=atecc608a`
  or `CRYPTO=auto`, the 2560), `ota_manifest.c`, `boot/boot_image.c` and the
  board's `BOARD_OTA_GATE_SRCS`; elsewhere `ota_manifest_none.c`.
  With `OTA_STAGE=0` it links `ota_stage_none.c`. `BOOT_AB=1` alone links
  `ota_ctl.c`, its floor file and `ota_auth.c`, and passes
  `-DTFW_FEATURE_OTA_CTL=1`, so an image without the stager confirms its trial
  too. `OTA_STAGE=1` on
  a board with no `OTA_STORE` is a build error. A serial image with the stager
  gets the `-stage` suffix; an Ethernet image without it gets `-nostage`.
  An architecture whose update path is its own names it in `ARCH_OTA_SRCS`
  (`mk/arch/esp32.mk`: `src/hal/esp32/hal_ota.c`, and `l0_floor.c` and
  `l0_floor_fuse.c` of `boot/hal/esp32/`). Those are then the stager on every image, in
  place of `ota_stage.c` and the store, with `ota_auth.c` and `boot/boot_image.c`, and
  `-DTFW_FEATURE_OTA_STAGE=1 -DTFW_FEATURE_OTA_INFO=1
  -DTFW_FEATURE_OTA_ACTIVATE=1 -DTFW_FEATURE_OTA_CTL=1 -DTFW_ARCH_OTA=1`.
- **Boot** (`mk/boot.mk`). `BOOT_STORE` (default `0`) links `boot_stage.c` or
  `boot_stage_none.c`. `boot_swap.c` is linked where the board has the slots
  (`BOOT_AB=1`, from the 2560's `profile.mk` or the optional seventh field `ab`
  of an MPS2 row) and the row is `BOOT_OTA=1` or `BOOT_STORE=1`.
  `boot_trial.c` is linked on every row. `BOOT_STORE` is the sixth field of a
  `BOOT_SUPPORTED` row ([secure-boot engineering](../secure-boot/engineering.md)),
  and `make bootloader` refuses `BOOT_OTA=1 BOOT_STORE=1` on every board.

## Tests

| Target | Covers |
|---|---|
| `make test` (`test_ota_stage`) | The stager against the NOR model: begin, data, end, status, and each refusal |
| `make host-test` (`test_ota_ctl_serial`) | `OTA_INFO`, `OTA_AUTH` and `OTA_CONFIRM` on a 2560 image without the stager: the trial and no staged image, the signed request, and the refusals that write nothing |
| `make boot-test` (`test_boot_stage`, `test_boot_stage_2560`, `test_boot_swap`, `test_boot_trial`, `test_boot_main`) | The copy, a cut copy, the swap and every cut point, rollback, confirm, the floor; listed in [architecture.md](architecture.md). `test_boot_main` runs tfw-boot's own `boot/boot_main.c`, its `main` renamed by the link, on the host board's in-place row: arm before the watchdog and the jump, an unconfirmed trial failed at the next reset, a settle, the floor refusals, and a reset before each write |
| `make integration-test-host` (`sdk/go/cmd/tfwctl`, `TestEthernetStagesAnImage`, `TestEthernetStagerRefusesALengthNotWholePages`, `TestE2EOTAStageResumesAfterALostFrame`) | `tfwctl ota-stage` (`Upload`) against `tfwsim` over serial and TCP, and its going on from `OTA_STATUS`'s count after a lost `OTA_DATA`, or on a board with `make hw-test HW_ETH=`; needs `make tfwsim` |
| `make boot-test` (`test_boot_prev`, `test_boot_settle`), `make host-test` (`test_ota_stage`) | The 328P/32U4 fall-back writes `TFW_BOOT_EE_FLAG_REFUSED` after a refusal and clears it after an unconfirmed trial; the flags byte stays inside the block's CRC; `OTA_INFO` reports it as flags bit 1 beside `FAILED` only (no 328P/32U4 image links `OTA_INFO`, and the 2560 does not write the bit) |
| `make host-test` (`test_image_seal`) | The sealer against the 2560 tfw-boot with p256-soft: the span is the wire vector's layout, a sealed region boots, the floor and a changed byte refuse it, the stream installs as the region, the largest image boots, and a span or signature for another image is refused; the envelope's length bytes and bytes after the image, as literals, and the page it can add |
| `make host-test` (`test_ota_manifest`) | `OTA_ACTIVATE`'s manifest check on a 2560 element stager, from `testdata/suit_vectors.h`: a good envelope marks; no envelope, a length of zero or past the padding, a flipped signature byte, another board's class id, an image the manifest does not name, a sequence that is not the trailer's version and a sequence below the floor each leave the store unmarked |
| `make host-test` (`test_imx95_ota_gate`) | The i.MX 95 gate: a signed trailer and envelope pass; another board's trailer, a bad trailer signature and a sequence below the floor are refused |
| `make test` (`test_esp_ota`) | The ESP32 session against a mock `esp_ota` (`test/mock/esp_ota_mock.c`): staging and its refusals, `OTA_INFO`, `OTA_AUTH`, `OTA_ACTIVATE`, `OTA_CONFIRM`, the floor and the trial's deadline |
| `make esp32-qemu-test` (`test/integration/esp32/qemu_test.py`) | Over Ethernet in QEMU: a tampered app refused at `OTA_END`; the app written to `ota_1`, with `ota_0` and `otadata` untouched until `OTA_ACTIVATE`; the trial boot, an unconfirmed trial rolled back, a signed confirm, a forged and a missing authorization refused, and the `tfw_floor` record |
| `make integration-test-cortex-m-wire` (`TestQEMUOTACycle`, `TestQEMUABInfo`, `TestQEMUABConfirm`, `TestQEMUABRollback`, `TestQEMUABWatchdog`, `TestQEMUABFloor`) | The store row and the `:ab` row on the MPS2 boards under QEMU: stage, activate, trial, confirm, roll back and the floor |
| `make integration-test-boot` | The real tfw-boot and application under simavr on three 2560 rows, `BOOT_OTA=1`, the store row and the soft row; it stages an image through a simulated W5500 as well as a W5100; the cases are in [architecture.md, "The OTA round under simavr"](architecture.md#the-ota-round-under-simavr-75-77) |

The simavr suite needs simavr and avr-gcc. It runs three fixed rows of one board
(`BOOT_INT_BOARD`; `BOOT_INT_ROW`, `BOOT_INT_STORE_ROW` and `BOOT_INT_SOFT_ROW`
in `mk/boot.mk`) whatever `BOARD` the caller set.

## Sizes

The boot sizes come from `make bootloader-check`, which builds every
`BOOT_SUPPORTED` row and checks it against the boot section. The application
sizes come from `make firmware`'s size check. `make bootloader-budget` breaks
tfw-boot down by part. The AVR boot sizes are in
[the split-gate table](#the-split-gate-measured-per-row) above; the rows are
described in [secure-boot/cli.md](../secure-boot/cli.md).

### The manifest check on the ATmega2560

The ATmega2560 application with and without the manifest check (item
3). The build is CI's row, `make firmware BOARD=atmega2560
CRYPTO=atecc608a` (the Ethernet image, W5100, stager on), read by `make
firmware`'s own size check. The toolchain is avr-gcc 14.2.0 (Debian gcc-avr
1:14.2.0-2, binutils-avr 2.43.50.20250108-1, avr-libc 1:2.2.1-1), unpacked as
in [wiznet-probe.md](../development/wiznet-probe.md), "Toolchain".

| Image | Flash | RAM |
|---|---|---|
| With the manifest check (`OTA_MANIFEST := 1`, the profile's: `src/core/ota_manifest.c`, `src/core/suit.c`) | 29 522 / 65 536 | 1 199 / 2 048 |
| Without (`OTA_MANIFEST=0`: `src/core/ota_manifest_none.c`) | 25 738 / 65 536 | 1 181 / 2 048 |
| The check's cost | 3 784 | 18 |

The ADR's estimate is about 3 086 bytes: 2 886 for the reader, linked against
stubs, plus up to 200 for the check.
