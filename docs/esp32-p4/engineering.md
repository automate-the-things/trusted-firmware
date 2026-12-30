# ESP32-P4 row: engineering status

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

The `esp32-p4` row of [SPEC.md](../SPEC.md) (#48), requirement by requirement,
against the code at the commit that last changed this table. The design is
[`architecture.md`](architecture.md); the slices still open are this page's
"Remaining slices"; the integration boundary is the ADR, [`adr-esp-idf-integration.md`](../multi-arch/adr-esp-idf-integration.md).

## 1. Inventory

### 1.1 Files of the port

| File | What it does |
|---|---|
| `mk/arch/esp32.mk` | Read only by an ESP32 board. Pins ESP-IDF `v5.5.5` (`ESP_IDF_VERSION`) and Espressif QEMU `esp_develop_9.2.2_20260417` (`ESP_QEMU_VERSION`). Names the tier (`ARCH_CRYPTO_TIERS := hmac-p256`), the OTA objects (`ARCH_OTA_SRCS`), the pulse backends (`ESP_PULSE ?= poll`, `ARCH_PULSE_SRCS_<backend>`) and the provisioning objects (`ARCH_PROV_SRCS_hmac-p256`). |
| `mk/arch/esp32-targets.mk` | `esp32-build` (see below) and `esp32-qemu-test`. |
| `mk/arch/esp32/CMakeLists.txt`, `main/CMakeLists.txt`, `main/Kconfig.projbuild`, `sdkconfig.defaults` | The ESP-IDF project (ADR decision 1, option 1c). One component registers exactly `TFW_SRCS`. `Kconfig.projbuild` carries `CONFIG_TFW_ETH_STATIC_IP` with its address, mask and gateway, and `CONFIG_TFW_PERIPH_SELFCHECK`. `sdkconfig.defaults` turns on app rollback and puts the partition table at `0x10000`. |
| `boot/hal/esp32/bootloader_components/main/CMakeLists.txt`, `layer0.ld`, `layer0_p4.ld` | Layer 0's bootloader component and its linker placement. Sources: `boot_l0.c`, `l0_gate.c`, `l0_floor.c`, `l0_floor_fuse.c`, `l0_floor_store.c`, `boot_hal_esp32.c`, `flash_span.c`, `measure_esp32.c`, `l0_crypto.c`, the trailer, COSE, handoff, platform and policy files of `boot/`, the generated key slot, `src/core/suit.c`, `src/core/suit_sig_classical.c`, the CRC, and the board's verify (`ESP_L0_VERIFY`). |
| `boot/hal/esp32/boot_l0.c` | Replaces `call_start_cpu0` (ADR decision 3, option 2c). Order: `bootloader_init`, the partition table, `settle_trial`, `bootloader_utility_get_selected_boot_partition`, `first_passing`, `bootloader_utility_load_boot_image`. `check_slot` runs `esp_image_verify`, reads the floor (`tfw_l0_floor_now`), runs `tfw_l0_gate`, checks `data.secure_version` (`tfw_l0_secure_version_check`) only under `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK`, and on a trial boot checks the activate authorization from `tfw_auth` (`tfw_l0_auth_read`, `tfw_l0_authorized`). Only a slot that passes is measured. `derive_cdi` computes `HMAC-SHA256(UDS, measurement)` through `ets_hmac_calculate_message` on the `HMAC_UP` key block. `first_passing` walks ESP-IDF's fallback order under the same gate; a refused slot is never loaded, and with none passing nothing runs. The handoff carries the trailer's `image_version` as the image version. |
| `boot/hal/esp32/l0_gate.c`, `l0_gate.h` | Layer 0's gate ([`architecture.md`](architecture.md) section 2.2): `tfw_l0_gate`, `tfw_l0_authorized` (activate), `tfw_l0_confirmed` (confirm). |
| `boot/hal/esp32/l0_floor.c`, `l0_floor.h`, `l0_floor_store.c`, `l0_floor_fuse.c` | Layer 0's software floor: the two-copy record in `tfw_floor` (`tfw_l0_floor_parse`), read by `tfw_l0_floor_now` and raised by `tfw_l0_floor_commit`; and the rule for ESP-IDF's `secure_version` (`tfw_l0_secure_version_check`) with its read of the eFuse (`tfw_l0_fuse_floor_read`) (architecture.md section 2.3). The application links `l0_floor.c` and `l0_floor_fuse.c` too. |
| `boot/hal/esp32/verify_p256_rom.c`, `verify_digest_soft.c`, `l0_crypto.c`, `measure_esp32.c`, `flash_span.c` | The verify (`p256-rom`: the ROM's ECDSA; `p256-soft`: the digest entry beside `boot/verify/verify_p256_soft.c`), the bootloader SHA-256 under `suit.c`, the measurement hash, and the flash span read. |
| `boot/hal/esp32/l0_seal.py` | `keyslot` writes the key slot C file from the image key. `seal` appends trailer v1 and the SUIT envelope and re-signs for secure boot v2 (architecture.md section 2.2). The harness also uses it for its mis-sealed images. |
| `boot/hal/esp32/boot_hal_esp32.c` | The boot HAL: flash read and page write on 4096-byte sectors, NVM on `tfw_plat`, the `tfw_auth` and `tfw_floor` records, the otadata write, the handoff in RTC-retained memory, reset cause, jump and reset. |
| `src/hal/esp32/hal_sys.c` | `app_main` hosts the superloop in one FreeRTOS task; tick, reset, reset-cause decode (`TFW_RESET_SOFTWARE`, `TFW_RESET_PANIC`). |
| `src/hal/esp32/hal_eth.c`, `hal_uart.c` | The TCP byte link on port 21574 (`TFW_ESP_WIRE_PORT`) behind `tfw_hal_uart_*` (ADR decision 5); DHCP or the static address. |
| `src/hal/esp32/hal_gpio.c`, `hal_adc.c`, `hal_pwm.c`, `hal_tone.c`, `hal_bus.c` | The peripheral HAL on ESP-IDF's drivers (ADR decision 2). |
| `src/hal/esp32/hal_pulse_rmt.c`, `hal_pulse.c` | `PULSE_IN` and `PULSE_CAPTURE`. The board's `ESP_PULSE` picks one. `rmt` (the P4): the RMT receiver times the edges in hardware. `esp32-build` refuses `rmt` on the classic `esp32`. `poll` (the default and the QEMU board's): the pin read against `esp_timer`. |
| `src/hal/esp32/hal_eeprom.c` | The EEPROM capability on `tfw_eeprom`, sector read-modify-write (`tfw_esp_part_write`; ADR decision 6). |
| `src/hal/esp32/hal_handoff.c` | `tfw_hal_handoff_block`: the RTC-retained handoff to `src/core/handoff.c`. |
| `src/hal/esp32/hal_board.c`, `hal_selfcheck.c`, `hal_esp32.h`, `hal_types.h` | Board glue, the self-check, partition names; the C6 enable held low (ADR, Consequences). |
| `src/hal/esp32/crypto_hmac_p256.c` | The `hmac-p256` provider (architecture.md section 2.1). `tfw_crypto_init` takes the CDI from the handoff (tier `SECURE_ELEMENT`) and derives the DeviceID (`deviceid_seed`, `deviceid_init`) through `src/crypto/deviceid_p256.c`. `tfw_crypto_algorithms` reports ECDSA P-256 once a UDS is found, and HMAC-SHA256 once a CDI is handed off. `tfw_crypto_sign` signs ES256 with RFC 6979 nonces; `tfw_crypto_pubkey` returns the 64-byte point; `tfw_crypto_verify_image` answers `UNSUPPORTED`. `tfw_crypto_random` takes the ADC1 lock (`BUSY` if held), turns the noise source on, calls `esp_fill_random` and turns it off. `tfw_crypto_verify_operator` is architecture.md section 2.5. No DS. `tfw_id` is reserved and not read. |
| `src/hal/esp32/hal_ota.c` | The OTA session on `esp_ota` (architecture.md section 2.3). |
| `src/hal/esp32/prov_uds.c` | The part HAL of `src/caps/provision_uds.c` in the `PROVISION=1` image (architecture.md section 2.4): `tfw_prov_uds_random`, `tfw_prov_uds_burn`, `tfw_prov_uds_hmac`. |
| `src/hal/esp32/hal_uds.h` | What `crypto_hmac_p256.c` and `prov_uds.c` share: the random fill under the ADC1 lock, and the lookup of the UDS's eFuse key block. |
| `src/hal/esp32/prov_bind.c` | The operator key's tag in the `PROVISION=1` image (architecture.md section 2.5): `tfw_prov_uds_store_block` writes the platform block back, `tfw_esp_prov_start` binds the key at every start. |
| `boards/esp32p4-poe/` | `board_profile.h` (`TFW_BOARD_ID` `0x80`, SUIT class ids), `board.c`, `profile.mk` (`ESP_TARGET := esp32p4`, `BOARD_TIERS := hmac-p256`, `ESP_L0_VERIFY := p256-rom`, `ESP_PULSE := rmt`, `AUTH_SESSION`, the factory flash size and SHA-256), `partitions.csv` (below), `sdkconfig.defaults` (EMAC and IP101, 32 MB flash, flash encryption in release mode), `sdkconfig.hil0` (the HIL-0 overlay, section 3). |
| `boards/esp32-qemu/` | The QEMU board, `0x81`, for both machines (`ESP_TARGETS := esp32c3 esp32`; ADR decision 8), tiers `hmac-p256` and `none`, `ESP_L0_VERIFY := p256-soft`, `ESP_ANTI_ROLLBACK_TARGETS := esp32c3`, with `sdkconfig.defaults.esp32` for the Xtensa run. |
| `test/integration/esp32/qemu_test.py`, `wirecheck/` | The QEMU harness (section 1.2). Its steps are in the module docstring. A fixed UDS is pinned to its DeviceID point (`deviceid_point`). `provision_efuses` burns it as `HMAC_UP` in `BLOCK_KEY1`, with the secure boot digest, through QEMU's download mode. `release` seals OTA releases with `l0_seal.py`. `provisioning` and `read_back` run the `PROVISION=1` image. `wirecheck` drives `sdk/go` over the emulated Ethernet: CAPS, `ATTEST` against `-deviceid`, the EEPROM mark, `-ota`, `-activate`, `-confirm`, `-info`, `-genkey`, `-app-name`. |
| `test/unit/test_board_esp32p4-poe.c`, `test_board_esp32-qemu.c` | Host tests of the two board profiles. |
| `test/unit/test_esp_crypto_hmac_p256.c` | The provider over the mocks in `test/mock/esp32/`: the DeviceID point and ES256 signature pinned to `test_deviceid_p256`'s literals. |
| `test/unit/test_esp_board.c` | `hal_board.c` over the mock gpio driver: the C6 enable is driven low before it is an output, pulled down and held, never driven high, and a refused step stops the init. |
| `test/unit/test_esp_ota.c`, `test_esp_wire.c`, `test_esp_pulse_rmt.c`, `test_provision_uds.c`, `test_deviceid_p256.c`, `test/unit/boot/test_boot_l0_esp32.c`, `test_boot_p256_rom.c`, `test_boot_l0_floor.c` | Host tests of the OTA session, the wire link, the RMT pulse, provisioning, the DeviceID derivation, layer 0's gate under both verifies and its software floor. |
| The `esp32` stage of `build/docker/devcontainer/Dockerfile` | ESP-IDF v5.5.5 and Espressif QEMU, built by `make docker-image-esp32`. |
| CI jobs `esp32-build` and `esp32-qemu-test` (`.github/workflows/ci.yml`) | `esp32-build` runs `make esp32-build BOARD=esp32p4-poe` and link-only builds of the QEMU board. `esp32-qemu-test` runs `make esp32-qemu-test-<target> ESP_QEMU_PART=<part>` nightly, on manual dispatch, in the merge queue when ESP32 paths change, and on a push to main that no green merge-queue run has proven. |

**`esp32-build`** (`mk/arch/esp32-targets.mk`):

- generates the RSA-3072 secure boot v2 signing key in the build directory on first use;
- takes the ES256 image key from `ESP_IMAGE_KEY`. The default is
  `test/testdata/keys/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem`, which
  `ESP_PRODUCTION=1` refuses. A missing named key stops the build;
- writes the key slot (`l0_seal.py keyslot`) and pins the image key in
  `tfw_plat.bin` (`tfwprov --bake-eeprom`), with the operator key of
  `OPERATOR_PUBKEY` when one is given;
- refuses an `ESP_SECURE_VERSION` (default 1) that is not a number, or is above
  `ESP_SEC_VER_MAX` (16, the bits of the eFuse field) or above `ESP_IMAGE_VERSION`. The release step
  takes the number, and raises it only for a release marked as closing a
  security hole ([the OTA user guide](../ota/user.md#the-esp32-floor));
- under anti-rollback (`ESP_ANTI_ROLLBACK`, the target in the board's
  `ESP_ANTI_ROLLBACK_TARGETS`) sets `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK`, and
  `CONFIG_BOOTLOADER_APP_SECURE_VERSION` from `ESP_SECURE_VERSION`; elsewhere
  the image carries `secure_version` 0;
- refuses `PROVISION=1` for a tier with no `ARCH_PROV_SRCS_<tier>`;
- applies the overlays in `ESP_SDKCONFIG_EXTRA`, runs `idf.py`, then
  `l0_seal.py seal ... --suit-emit` (`ESP_L0_SEAL`);
- writes `$(BUILD_DIR)/esp32/<board>-<target>-<tier>[-uccs-v3][-prov]/trusted-firmware.bin`
  with `tfw_plat.bin` beside it, and with `ALIAS_UCCS_V3=1` the image's
  reference, `trusted-firmware.coswid`; an application build adds `$(APP_SUFFIX)` to
  the directory. The example application's image is built as well, unless
  `ESP_APP_EXAMPLE=0`, `APP_DIR` is set or the build is `PROVISION=1`.

**`partitions.csv`** (both boards up to the slots): `tfw_plat` (`0x40`) `0x11000`, one 4 KB
encrypted sector; `tfw_id` (`0x41`) `0x12000`; `tfw_eeprom` (`0x42`)
`0x13000`, encrypted too; `otadata` `0x14000`; `tfw_auth` (`0x43`) `0x16000`, one sector;
`tfw_floor` (`0x44`) `0x17000`, 8 KB; on the P4, `ota_0` `0x20000` and `ota_1`
`0x620000`, 6 MB each, in the first 16 MB of the 32 MB part. The QEMU board's
slots are `0x20000` and `0x200000`, `0x1E0000` each.

### 1.2 What `make esp32-qemu-test` proves

`esp32-qemu-test` runs `esp32-qemu-test-esp32c3` (`hmac-p256`, its
`PROVISION=1` image, an image with the operator session, the example
application, and that application on version 3 of the claims set) and then `esp32-qemu-test-esp32` (`none`). The secure boot key and the eFuse image are
generated at test time; the ES256 image key defaults to the committed
development key (`ESP_DEV_IMAGE_KEY`). The steps
are in `qemu_test.py`'s docstring:

- the ROM verifies the bootloader and the bootloader the app (secure boot v2);
  layer 0's measurement equals the image's own SHA-256;
- on `esp32c3`, the CDI equals `HMAC-SHA256(UDS, measurement)` computed on
  the host, the DeviceID is the P-256 point the host derives from the UDS, and
  `ATTEST` verifies as ES256 under it (`wirecheck -deviceid`);
- all three survive a soft reset and a cold start, and an EEPROM mark written
  over the wire survives both;
- `sdk/go` answers PING, CAPS (board `0x81`, the expected tier) and SYS_INFO
  over the emulated Ethernet;
- an image with one byte flipped and its checksum and digest fixed up is
  refused: no measurement, no wire;
- a trailer byte flipped and nothing re-signed is refused by secure boot v2;
- layer 0's gate refuses an image sealed for another board, signed by another
  ES256 key, with its measurement or signature flipped, with a SUIT byte
  flipped, or, under anti-rollback, with a `secure_version` above its
  trailer's version;
- the example application image boots and reports its name
  (`wirecheck -app-name`);
- the same application built with `ALIAS_UCCS_V3=1` answers `ATTEST_CERT` with
  the layers `fw` and `app`, each with its reference's tag-id and digests, and
  the reference CoSWID holds the sealed image's SHA-256
  (`wirecheck -reference`);
- OTA: a tampered image fails at `OTA_END`; the image lands in the inactive
  slot only; `OTA_ACTIVATE` without `OTA_AUTH` is refused;
- an activate authorized by another key is refused at reset and
  `ota_0` runs; an unconfirmed trial rolls back at its deadline; a confirmed
  release stays, with floor 2 in `tfw_floor`; a confirm by another key is
  refused;
- on `esp32c3`, a confirmed release with an unchanged `ESP_SECURE_VERSION`
  leaves QEMU's file-backed eFuse as it was, and one with a higher number
  advances it;
- on `esp32`, layer 0's software floor refuses an image below it;
- on `esp32c3`, the `PROVISION=1` image (architecture.md section 2.4) burns a UDS from the
  noise source, returns its DeviceID point, refuses a second burn, and the
  eFuse file read offline holds one protected `HMAC_UP` key that derives the
  point; the next normal boot attests under it;
- on `esp32c3`, that image leaves the operator key's tag in the platform block
  and changes no other byte but the CRC; an image with the operator session,
  on the same eFuses and block, refuses a stranger's signature and opens the
  session for the operator's (`wirecheck -operator-key`).

It proves nothing on the P4 itself. The P4 image is built in CI and runs only
on the bench (section 3).

## Requirements

One line per requirement of the row's text (`docs/SPEC.md`, row `esp32-p4`).
Every file and test named below is on main; a test is a file under `test/unit/` or `test/unit/boot/`, or a test
binary `mk/boot.mk` builds from one (`test_boot_l0_esp32_rom`,
`test_boot_l0_esp32_sha` from `test_boot_l0_esp32.c`,
`test_boot_measure_esp32_classic` from `test_boot_measure_esp32.c`), or a
`make` target. The slices still open follow the table.

### Row status

Done: in the code and pinned by a host test, by `make esp32-qemu-test`, or by
both. Partial: done on the host and in QEMU, with the silicon run or an owner
decision still to come, named in the last column. Not started: not in the
code; only the ESP-TEE line is in that state. "Bench" is the bench host's P4
(section 3); "owner" is a decision only the owner takes, an eFuse burn among
them.

| Requirement | Status | Implemented at | Pinned by | Left |
|---|---|---|---|---|
| The firmware core is a HAL port on ESP-IDF | partial | `src/hal/esp32/` (`hal_sys.c`, `hal_uart.c`, `hal_eth.c`, `hal_gpio.c`, `hal_adc.c`, `hal_pwm.c`, `hal_tone.c`, `hal_bus.c`, `hal_pulse_rmt.c`, `hal_eeprom.c`, `hal_handoff.c`, `hal_board.c`, `hal_selfcheck.c`, `hal_pulse.c`); `mk/arch/esp32.mk`, `mk/arch/esp32/` | `test_esp_wire`, `test_esp_ota`, `test_esp_pulse_rmt`, `test_esp_crypto_hmac_p256`, `test_esp_board`, `test_esp_sys` (the self-check runs only after a good board init), `test_esp_selfcheck` (the bench self-check's verdicts, over the real `hal_eeprom.c`: the whole 4 KB sector the EEPROM test writes in is saved first and put back after any failed step, a program failure after the erase included; the bus lines fail on an I2C ACK or timeout at the empty address, a failed SPI transfer, or a 1-Wire presence pulse or low line), `test_esp_hal_eeprom` (`hal_eeprom.c` over NOR partitions of `partitions.csv`'s sizes: a span past the end is `TFW_ERR_RANGE` and touches nothing, a write rewrites only the 4 KB sectors whose bytes change and reads back exactly, no partition is `TFW_ERR_UNSUPPORTED`, a refused read, erase or write is `TFW_ERR_INTERNAL`, a refused read or erase leaves the store as it was); `test_esp_eeprom_mutate` (`hal_eeprom.c`'s EEPROM capability and platform block); `test_esp_sys_mutate`, `test_esp_sys_mutate_c3` (`hal_sys.c`, its P4 and esp32c3 builds); `test_esp_uart_mutate` (`hal_uart.c`, the byte link); `test_esp_gpio_mutate`; `test_esp_adc_mutate`, `test_esp_adc_nounit_mutate` (`hal_adc.c` on a part whose ADC comes up and one whose ADC does not); `test_esp_adc` (an ADC that cannot be brought up stays down); `test_esp_pwm_mutate`; `test_esp_tone_mutate`; `test_esp_tone_mode_pulse` (TONE, then MODE on the same pin, then PULSE_CAPTURE: the capture does not loop back a pin that is now an input); `test_esp_pulse_mutate` (`hal_pulse.c`); `test_esp_bus_mutate` (`hal_bus.c`'s I2C, SPI and 1-Wire); `test_esp_pins` (the pin HALs linked together); `test_esp_board_mutate` (`hal_board.c` as the PoE board builds it, the enable at GPIO 54); CI's `esp32-build BOARD=esp32p4-poe` compiles the P4 image; `make esp32-qemu-test` runs it on the QEMU board; on silicon, the bench page's feature matrix (`../development/bench/esp32-p4.md`, "Runs on the board: feature matrix"), all on `CRYPTO=none` images: the boot, `hal_eth.c` at a static address and the wire; and with `CONFIG_TFW_PERIPH_SELFCHECK` (off by default) the self-check, where the C6 enable, `hal_gpio.c` and `hal_eeprom.c` are verified and the ADC, PWM, tone, pulse, I2C, SPI and 1-Wire checks are partly | the SPI read-back of the image's own bytes on the board (slice 1, #569); a crypto tier on the board (slice 2) |
| …and a boot-HAL port | done | `boot/hal/esp32/` (`boot_l0.c`, `boot_hal_esp32.c`, `measure_esp32.c`, `flash_span.c`, `l0_floor.c`, `l0_floor_store.c`) | `test_boot_measure_esp32`, `test_boot_measure_esp32_classic`, `test_boot_flash_span`, `test_boot_l0_esp32_sha`; `test_boot_hal_esp32_mutate`, `test_boot_hal_esp32_mutate_p4` (`boot_hal_esp32.c` over ESP-IDF stand-ins, with the real `flash_span.c`); `test_boot_measure_esp32_flash` (the application region read through the boot HAL's flash); `test_boot_l0_esp32_mutate` (`boot_l0.c` driven whole through `call_start_cpu0`); `test_boot_l0_crypto_mutate`, `test_boot_l0_crypto_mutate_sha` (`l0_crypto.c`'s SHA-256 against `measure_soft.c`'s and `measure_esp32.c`'s); `test_boot_verify_digest_soft_mutate` (`verify_digest_soft.c`, layer 0's digest verify on the p256-soft tier); `scripts/test_esp32_rtc_reserve.py` (the CDI handoff reserve agrees with `TFW_BOOT_HANDOFF_LEN`); `scripts/test_esp32_port.py` (with no ESP-IDF in CI: every HAL and boot-HAL file is in an image, no image links another HAL, every called function is defined); `make esp32-qemu-test`; on silicon, the bench page's row "Layer 0 checks the application at boot" (`tfw-l0: app at 0x20000 verified`) | — (the CDI on silicon is the CDI row's) |
| Secure boot v2 (RSA) composed, never re-implemented | partial | `mk/arch/esp32-targets.mk` (key, `espsecure.py` re-sign after the seal); `boot_l0.c` calls `esp_image_verify` | `make esp32-qemu-test`: the ROM verifies the bootloader and the bootloader the app, a flipped image is refused | Burning the key digest on the P4: owner (HIL-2) |
| Flash encryption composed | partial | `boards/esp32p4-poe/sdkconfig.defaults` (release mode) | CI's `esp32-build` builds with it | Enabling it on the P4: owner (HIL-3), and release vs development mode |
| Partition table composed | done | `boards/esp32p4-poe/partitions.csv` (`tfw_plat`, `tfw_id`, `tfw_eeprom`, `otadata`, `tfw_auth`, `tfw_floor`, `ota_0`, `ota_1`) | CI's `esp32-build` builds the P4's; `make esp32-qemu-test` boots from the QEMU board's, the same layout; `test_board_esp32p4-poe` (`test_the_trailer_bound_is_16_mib_less_the_trailer`, the slot bound); `scripts/test_esp32_partitions.py` (each ESP32 board's `partitions.csv`); on silicon, the bench page's rows "HIL-0 flash: the erase and the four images" and "Layer 0 checks the application at boot" (the P4 booted `ota_0` at `0x20000`) | — |
| OTA composed on `esp_ota`, the floor from layer 0's software record in `tfw_floor`, raised only by layer 0 after a verified confirm | partial | `src/hal/esp32/hal_ota.c`; `boot_l0.c` checks the `OTA_AUTH` authorization at reset | `test_esp_ota`, `test_esp_wire`; `test_boot_l0_floor` (the two-copy record, its raise and its lost copies); `test_esp_ota_mutate` (`hal_ota.c`'s OTA session under seeded mutation); `test_esp_app_ota` (the application linked as `mk/arch/esp32.mk` links it, over `hal_ota.c`: `RESET(1)` refused); `make esp32-qemu-test` steps 8–11 | The eFuse floor is off on this board; turning it on and each advance: owner (HIL-4) |
| Layer 0 verifies trailer v1 and the SUIT manifest with ES256 before the CDI (`docs/SPEC.md` row `ota`, item 23) | done | `boot/hal/esp32/l0_gate.c`, `verify_p256_rom.c` on the P4, `l0_crypto.c`, `l0_seal.py` | `test_boot_l0_esp32`, `test_boot_l0_esp32_rom`, `test_boot_p256_rom`; `test_boot_l0_gate_mutate` (`l0_gate.c` under seeded mutation: a slot with exactly the trailer's room, a trailer for another board); `make esp32-qemu-test` steps 2 and 6 | On silicon: the bench page's row "Layer 0 checks the application at boot" (`../development/bench/esp32-p4.md`), layer 0 `verified` before the app ran; with no UDS burned, the CDI half is HIL-1's |
| The CDI is `HMAC(UDS, measurement)` from the eFuse UDS through the HMAC peripheral | partial | `boot_l0.c` (`derive_cdi`), handed off through `hal_handoff.c` | `make esp32-qemu-test` on the esp32c3 (CDI fingerprint against the host's HMAC); `test_esp_crypto_hmac_p256` (the provider takes only a CDI handed off for its tier, and not an all-zero one); `test_esp_handoff`, `test_esp_handoff_mutate` (`hal_handoff.c`, the application's side of the CDI handoff block in the RTC reserve) | Burning the P4's UDS: owner (HIL-1) |
| The DeviceID is ECDSA P-256, derived from the same UDS, never stored | done | `src/hal/esp32/crypto_hmac_p256.c` over `src/crypto/deviceid_p256.c` | `test_esp_crypto_hmac_p256` (the point and the ES256 signature of UDS `0x00..0x1f` are `test_deviceid_p256`'s literals, the key block the peripheral is asked for is the `HMAC_UP` one found, the DeviceID does not move with the measurement, no UDS or a refusing peripheral is `NOT_PROVISIONED`); `test_esp_hmac_p256_mutate` (`crypto_hmac_p256.c` under seeded mutation); `test_deviceid_p256`; `make esp32-qemu-test` (`wirecheck -deviceid`) | On silicon after HIL-1 |
| The evidence is TCG DICE through go-xkms device-attest-01 | partial | `mk/firmware.mk` links `src/caps/alias.c` and `csr.c` on the `hmac-p256` tier (`ATTEST_CERT`, `ATTEST_CSR`) | `test_esp_alias_hmac_p256` (the alias certificate's subject is the UDS's DeviceID, it verifies under it, notSecure clear; no UDS is `NOT_PROVISIONED`) | On silicon after HIL-1; the root type is slice 7 |
| The DICE layer moves into ESP-TEE once ESP-IDF supports it on the P4 ([ADR](../multi-arch/adr-mcu-dice-attestation.md)) | not started | — (until then the HMAC-peripheral design of the lines above stands) | — | ESP-IDF's ESP-TEE support for the P4 |
| No firmware TPM ([ADR](../multi-arch/adr-mcu-dice-attestation.md)) | done | No firmware TPM source | none: a decision | — |
| The DS peripheral is not used; no RSA DeviceID | done | No DS source; `crypto_hmac_p256.c` | `test_board_esp32p4-poe` (`test_attest_is_on_with_the_p256_deviceid`) | — |
| No key leaves the part in the clear | done | `src/hal/esp32/prov_uds.c` burns the UDS read- and write-protected; the scalar is zeroed after each use (`crypto_hmac_p256.c`, `deviceid_p256.c`) | `test_provision_uds`; `test_esp_prov_uds_mutate` (`prov_uds.c` under seeded mutation); `test_esp_opsess` (the operator session's tag comes from the HMAC peripheral, and no UDS is no session); `test_deviceid_p256` (`test_signing_zeroes_the_scalar_and_the_rfc_state`); `make esp32-qemu-test` step 12 | The burn on the P4: owner (HIL-1) |
| The wire protocol over Ethernet | done | `src/hal/esp32/hal_eth.c` (EMAC and IP101, DHCP or a static address), `hal_uart.c` (TCP on port 21574) | `test_esp_wire`; `test_esp_eth_mutate`, `test_esp_eth_mutate_p4` (`hal_eth.c` under seeded mutation); `test_esp_wire_auth` (an operator grant belongs to the TCP connection that earned it); `make esp32-qemu-test` (`wirecheck` over the emulated Ethernet); `scripts/test_esp32_qemu_helpers.py`, `scripts/test_esp32_qemu_wait.py`, `scripts/test_esp32_qemu_constants.py` (the QEMU suite's helpers, its wait, and its copied firmware constants held to their source); `scripts/test_esp32_mk.py` (a static address is a dotted quad with no leading zero; both QEMU runs run, in order); on silicon, the bench page's rows "Ethernet link at a static address" and "The wire over TCP, `wirecheck`" (PING, CAPS, SYS_INFO, ATTEST refused on the none tier) | — (ES256 `ATTEST` over the wire on the P4 waits on HIL-1) |
| The C6 stays off, its radio never enabled | done | `src/hal/esp32/hal_board.c` holds the C6 enable low | `test_board_esp32p4-poe` (`test_the_coprocessor_enable_is_gpio_54`); `test_esp_board` (against the P4's profile: driven low before it is an output, pulled down, held, never driven high; a refused step is `TFW_ERR_INTERNAL` and nothing after it runs); `test_esp_board_nocoproc_mutate` (a board with no co-processor: the bring-up touches no pin); `test_esp_selfcheck` (a high pad fails the check, the enable is left low and held); on silicon: GPIO 54's pad, read with its input buffer on and the output held low, reads 0 on the board after `hal_board.c` (`../development/bench/esp32-p4.md`, the row "Self-check: C6 enable") | — (the C6's own `CHIP_PU` is not probed) |
| Per-architecture code only behind the HAL, the boot HAL and the board profiles | done | `src/hal/esp32/`, `boot/hal/esp32/`, `boards/esp32p4-poe/` | `make lint-conditionals`, `make lint-arch-leak` | — |
| Board id `0x80`, the first in the ESP32 range | done | `boards/esp32p4-poe/board_profile.h` | `test_board_esp32p4-poe` (`test_the_board_is_the_first_esp32_id`); `sdk/go/boardid_test.go` | — |

One sentence of the row's text is not a requirement on the code and has no
line: "The AVR gate (#7) is lifted for this row" (a decision about the order of work; the gate still holds the
other ESP32 parts, `../esp32/engineering.md`).

## Test strategy

The host tests pin the logic and `make esp32-qemu-test` runs the composed boot
chain on the emulated `esp32c3` and `esp32`. Neither proves anything on the P4.
Each bench step below needs the owner's written decision, because an eFuse
cannot be put back.

Every bench step first runs the checks of section 3, "Before any write",
against [the bench page](../development/bench/esp32-p4.md).

| Requirement | Tier | Existing test | Missing case (bench) | Pass condition |
|---|---|---|---|---|
| UDS burn, no key in the clear (HIL-1) | host, QEMU | `test/unit/test_provision_uds.c`: `test_genkey_returns_the_pinned_point_of_the_uds_it_burned`, `test_no_reply_carries_the_uds`, `test_no_free_key_block_is_its_own_status` | the `PROVISION=1` image burns the UDS on the P4; a second burn is then asked for | one key block has purpose `HMAC_UP` and is read- and write-protected; the second burn is refused; no other eFuse changes |
| DeviceID from the UDS (HIL-1) | host, QEMU | `test/unit/test_esp_crypto_hmac_p256.c`: `test_the_deviceid_is_the_pinned_point_of_the_uds`, `test_the_deviceid_does_not_move_with_the_measurement` | `wirecheck -deviceid` after a soft reset, a cold start and a reflash with another image | the point equals the one the burn returned, every time |
| CDI and evidence (HIL-1) | host, QEMU | `test/unit/test_esp_alias_hmac_p256.c`: `test_the_certificate_verifies_under_the_deviceid`, `test_no_uds_is_not_provisioned_and_no_certificate` | `ATTEST` and `ATTEST_CERT` over the wire on the P4 | `ATTEST` verifies as ES256 and the certificate verifies under the DeviceID; the measurement is the flashed image's |
| Secure boot v2 (HIL-2) | host, QEMU | `test/unit/boot/test_boot_l0_esp32.c`: `test_a_bit_flipped_image_is_refused` (layer 0); `make esp32-qemu-test` (the ROM and bootloader checks) | after the digest burn, start the signed image, then one with a flipped byte, then a bootloader signed by another key | only the signed image starts; the others give no measurement and no wire answer |
| Flash encryption (HIL-3) | CI build only | none; `esp32-build` compiles it | after enabling, reflash by the chosen mode's path and read the flash back | `SPI_BOOT_CRYPT_CNT` is set; the application slot does not read back as plaintext; layer 0 is still `verified` |
| Anti-rollback floor (HIL-4) | host, QEMU | `test/unit/test_esp_ota.c`: `test_activate_refuses_an_image_below_the_floor`, `test_no_confirm_at_the_deadline_resets_into_the_rollback`; `test/unit/boot/test_boot_l0_esp32.c`: `test_an_image_below_the_floor_is_refused` | confirm a release that advances `SECURE_VERSION`, then offer an older image; let one trial expire unconfirmed | the older image is refused; the floor advances only on the confirmed release |
| Download mode and JTAG (HIL-5) | bench only | none; no code of this repository | after the chosen burns, try a serial download and a JTAG attach | each disabled interface refuses; the summary shows only the chosen fuses changed |

Order: HIL-1, HIL-2, HIL-3, HIL-4, HIL-5. HIL-5 is last because it may end all
reflashing. Any change after HIL-2 or HIL-3 must first pass
`make esp32-qemu-test`, because the factory image no longer restores the board.

## 3. Hardware-in-the-loop on the bench P4

**Before any write:** read the chip id, flash id and `espefuse summary`, and
read the whole flash again. Compare them with
[`../development/bench/esp32-p4.md`](../development/bench/esp32-p4.md): the
flash SHA-256, and every security eFuse in its table (all unburned,
`KEY_PURPOSE_0`–`5` `USER`, `SECURE_VERSION` 0). Any difference stops the lane
and is reported; nothing is written over a state that is not the recorded
one. The summary is recorded before and after. One device per lane, and no
serials, MACs, addresses or host names in the repository.

| Step | What it writes | Reversible | Decision |
|---|---|---|---|
| HIL-0 | Flash only: our bootloader, partition table at `0x10000`, `tfw_plat` with the image key pin, the app. Secure boot and flash encryption **off**, through the overlay `boards/esp32p4-poe/sdkconfig.hil0` in `ESP_SDKCONFIG_EXTRA` (the profile turns flash encryption on in release mode, `boards/esp32p4-poe/sdkconfig.defaults`). Layer 0's ES256 check still runs. | Yes: `make board-restore` | The lane's |
| HIL-1 | **Burns the UDS** into a key block, purpose `HMAC_UP`, read-protected. | No | **Owner** |
| HIL-1b | Option (b) of [`architecture.md`](architecture.md) section 2.1 only: **burns an ECDSA key block**. | No | **Owner** (not recommended now) |
| HIL-2 | **Enables secure boot v2**: burns the key digest and `SECURE_BOOT_EN`. From then on only a bootloader signed with that key boots; the factory bootloader is unsigned. | No, and it ends the flash restore (below) | **Owner** |
| HIL-3 | **Enables flash encryption**: burns its key and `SPI_BOOT_CRYPT_CNT`. Development mode allows reflashing plaintext a limited number of times; release mode forbids it (ADR, Consequences; profile comment). | No | **Owner**, and separately release vs development mode |
| HIL-4 | **Advances `SECURE_VERSION`** on a confirmed OTA. | No; finite bits | **Owner** (the release policy, architecture.md section 2.3) |
| HIL-5 | Disables download mode or JTAG (`DIS_DOWNLOAD_MODE`, `ENABLE_SECURITY_DOWNLOAD`, `DIS_PAD_JTAG`, `DIS_USB_JTAG`). | No; may end all reflashing | **Owner** |

No ESP-IDF first boot is allowed to burn an eFuse on its own: every image
flashed before an owner decision is built with secure boot and flash
encryption off, so its bootloader cannot burn them at first boot.

**Restore.** `make board-restore BOARD=esp32p4-poe` with the factory image
from the bench host's record directory, checked for size and SHA-256 against
`FACTORY_FLASH_BYTES` and `FACTORY_FLASH_SHA256` before the port opens
(`docs/development/bench/esp32-p4.md`, "Restore"). It restores the flash only
and never touches an eFuse. It is a full restore through HIL-0 and HIL-1 (an
unused `HMAC_UP` block does not stop the factory app). After HIL-2 the factory
image no longer boots, because its bootloader is unsigned; after HIL-3 a
plaintext image no longer boots. So every burn is recorded on the bench page
before it is made, and the factory restore is declared ended at HIL-2.

## Remaining slices

Every open slice below but 7 needs the bench P4; slices 2 to 6 also need the
owner's written decision first, because an eFuse cannot be put back. Each run
records `espefuse summary` before and after on
`../development/bench/esp32-p4.md`.

1. **The pin peripherals on silicon** (hardware, no eFuse): the SPI bus is
   left (#569). The bench page's self-check rows record every check run on the
   board, but the recorded SPI run saw the transfer's status only. The
   self-check now also compares the bytes read back with the bytes sent, and
   that has no recorded board run. A check of I2C or 1-Wire against a device
   needs one wired to the header, outside this row.
2. **HIL-1, the UDS burn** (owner, hardware): `src/hal/esp32/prov_uds.c`'s
   `PROVISION=1` image burns the `HMAC_UP` block, then a `CRYPTO=hmac-p256`
   build on the P4, proven by `wirecheck -deviceid` and ES256 `ATTEST` over
   the wire with the DeviceID stable across reboots, recorded on the bench
   page; it closes the CDI, DeviceID and no-key-in-the-clear lines.
3. **HIL-2, the secure-boot key digest** (owner, hardware):
   `mk/arch/esp32-targets.mk`'s signing key burned and
   `boards/esp32p4-poe/sdkconfig.defaults`' secure boot on, proven on the
   bench by the P4 refusing a flipped image as `make esp32-qemu-test` does.
4. **HIL-3, flash encryption** (owner, hardware): release or development
   mode in `boards/esp32p4-poe/sdkconfig.defaults`, proven on the bench by
   `SPI_BOOT_CRYPT_CNT` set and layer 0 still `verified` after the reflash.
5. **HIL-4, the eFuse floor** (owner, hardware): enabling ESP-IDF's anti-rollback for `esp32p4` (`ESP_ANTI_ROLLBACK_TARGETS` in `boards/esp32p4-poe/profile.mk`), which advances `SECURE_VERSION`; `src/hal/esp32/hal_ota.c` only reads the fuse. Proven on the bench by an image below
   the floor refused as `test_esp_ota` and `make esp32-qemu-test` steps 8–11
   pin on the host and in QEMU.
6. **HIL-5, download mode and JTAG** (owner, hardware): whether to burn
   `DIS_DOWNLOAD_MODE`, `ENABLE_SECURITY_DOWNLOAD`, `DIS_PAD_JTAG` and
   `DIS_USB_JTAG` (section 3); no file of this repository changes, the
   bench page records the summary. It may end all reflashing of the board.
7. **The root type for an on-die eFuse UDS** (another project): go-xkms item
   76, a root-type value in the DICE chain, done in go-xkms first; this
   repository then carries it in the alias certificate's evidence
   (`src/caps/alias.c`), proven by `test_alias` and go-xkms's verdict no
   longer `RootTypeUnreported` (row `dice-attestation`). The alias
   certificate's DiceTcbInfo `vendorInfo` carries the hardware root type on
   this tier (TBS 415 bytes, 520 for v2); go-xkms reports it only on the
   endorsed DeviceID path, where the hardware root type is asserted.

8. **The operator key's tag** (no board, no eFuse): done. The `PROVISION=1`
   image writes `operator_bind` as architecture.md section 2.5 says, in
   `src/hal/esp32/prov_bind.c`, linked by `ARCH_PROV_SRCS_hmac-p256` only.
   Pinned over the fuse simulation by `test_efuse_sim_uds`,
   `test_provision_uds` and `test_esp_opsess`; by
   `scripts/prov-absent-check.py`, which refuses a production image that
   links it; and by `make esp32-qemu-test` step 13. The P4's own tag is
   written when slice 2 has burned its UDS
   ([`../boards/esp32p4-provisioning.md`](../boards/esp32p4-provisioning.md#the-operator-key)).

When slices 1 to 6 are run, the owner can mark the SPEC row shipped; slice 7
is shared with row `dice-attestation`.
