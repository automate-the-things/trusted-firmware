# ESP32-P4 row: engineering status

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

The `esp32-p4` row of [SPEC.md](../SPEC.md) (#48), requirement by requirement,
against the code at the commit that last changed this table. The design and
its slices are [`esp32-p4-design.md`](../multi-arch/esp32-p4-design.md); the integration
boundary is the ADR, [`adr-esp-idf-integration.md`](../multi-arch/adr-esp-idf-integration.md).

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
code; no requirement is in that state. "Bench" is the bench host's P4 (design
section 4); "owner" is a decision only the owner takes, an eFuse burn among
them.

| Requirement | Status | Implemented at | Pinned by | Left |
|---|---|---|---|---|
| The firmware core is a HAL port on ESP-IDF | partial | `src/hal/esp32/` (`hal_sys.c`, `hal_uart.c`, `hal_eth.c`, `hal_gpio.c`, `hal_adc.c`, `hal_pwm.c`, `hal_tone.c`, `hal_bus.c`, `hal_pulse_rmt.c`, `hal_eeprom.c`, `hal_handoff.c`, `hal_board.c`, `hal_selfcheck.c`, `hal_pulse.c`); `mk/arch/esp32.mk`, `mk/arch/esp32/` | `test_esp_wire`, `test_esp_ota`, `test_esp_pulse_rmt`, `test_esp_crypto_hmac_p256`, `test_esp_board`, `test_esp_sys` (the self-check runs only after a good board init), `test_esp_selfcheck` (the bench self-check's verdicts, over the real `hal_eeprom.c`: the whole 4 KB sector the EEPROM test writes in is saved first and put back after any failed step, a program failure after the erase included; the bus lines fail on an I2C ACK or timeout at the empty address, a failed SPI transfer, or a 1-Wire presence pulse or low line), `test_esp_hal_eeprom` (`hal_eeprom.c` over NOR partitions of `partitions.csv`'s sizes: a span past the end is `TFW_ERR_RANGE` and touches nothing, a write rewrites only the 4 KB sectors whose bytes change and reads back exactly, no partition is `TFW_ERR_UNSUPPORTED`, a refused read, erase or write is `TFW_ERR_INTERNAL`, a refused read or erase leaves the store as it was); `test_esp_eeprom_mutate` (`hal_eeprom.c`'s EEPROM capability and platform block); `test_esp_sys_mutate`, `test_esp_sys_mutate_c3` (`hal_sys.c`, its P4 and esp32c3 builds); `test_esp_uart_mutate` (`hal_uart.c`, the byte link); `test_esp_gpio_mutate`; `test_esp_adc_mutate`, `test_esp_adc_nounit_mutate` (`hal_adc.c` on a part whose ADC comes up and one whose ADC does not); `test_esp_adc` (an ADC that cannot be brought up stays down); `test_esp_pwm_mutate`; `test_esp_tone_mutate`; `test_esp_tone_mode_pulse` (TONE, then MODE on the same pin, then PULSE_CAPTURE: the capture does not loop back a pin that is now an input); `test_esp_pulse_mutate` (`hal_pulse.c`); `test_esp_bus_mutate` (`hal_bus.c`'s I2C, SPI and 1-Wire); `test_esp_pins` (the pin HALs linked together); `test_esp_board_mutate` (`hal_board.c` as the PoE board builds it, the enable at GPIO 54); CI's `esp32-build BOARD=esp32p4-poe` compiles the P4 image; `make esp32-qemu-test` runs it on the QEMU board; on silicon, the bench page (`../development/bench/esp32-p4.md`): "HIL-0" (boot, `hal_eth.c` and the wire, `CRYPTO=none`), "Row 48: the wire over Ethernet on VLAN 101" (a static address), "Row 48: the HAL peripherals with no external wiring" (`hal_gpio.c`, `hal_adc.c`, `hal_pwm.c`, `hal_tone.c`, `hal_pulse_rmt.c`, `hal_eeprom.c`'s 16-byte check and the C6 enable read at its pad, with `CONFIG_TFW_PERIPH_SELFCHECK`, off by default) and "Row 48: the development key provisioned, then the self-check with the bus lines" (all eleven self-check lines, the three `hal_bus.c` lines and the whole-sector EEPROM save and restore included, the eFuse summaries byte-identical) | a crypto tier on the board (slice 2) |
| …and a boot-HAL port | done | `boot/hal/esp32/` (`boot_l0.c`, `boot_hal_esp32.c`, `measure_esp32.c`, `flash_span.c`, `l0_floor.c`, `l0_floor_store.c`) | `test_boot_measure_esp32`, `test_boot_measure_esp32_classic`, `test_boot_flash_span`, `test_boot_l0_esp32_sha`; `test_boot_hal_esp32_mutate`, `test_boot_hal_esp32_mutate_p4` (`boot_hal_esp32.c` over ESP-IDF stand-ins, with the real `flash_span.c`); `test_boot_measure_esp32_flash` (the application region read through the boot HAL's flash); `test_boot_l0_esp32_mutate` (`boot_l0.c` driven whole through `call_start_cpu0`); `test_boot_l0_crypto_mutate`, `test_boot_l0_crypto_mutate_sha` (`l0_crypto.c`'s SHA-256 against `measure_soft.c`'s and `measure_esp32.c`'s); `test_boot_verify_digest_soft_mutate` (`verify_digest_soft.c`, layer 0's digest verify on the p256-soft tier); `scripts/test_esp32_rtc_reserve.py` (the CDI handoff reserve agrees with `TFW_BOOT_HANDOFF_LEN`); `scripts/test_esp32_port.py` (with no ESP-IDF in CI: every HAL and boot-HAL file is in an image, no image links another HAL, every called function is defined); `make esp32-qemu-test`; on silicon, the bench page's "Runs" and "HIL-0 on main's image" (`tfw-l0: app at 0x20000 verified, measurement …`, then the app loaded) | — (the CDI on silicon is the CDI row's) |
| Secure boot v2 (RSA) composed, never re-implemented | partial | `mk/arch/esp32-targets.mk` (key, `espsecure.py` re-sign after the seal); `boot_l0.c` calls `esp_image_verify` | `make esp32-qemu-test`: the ROM verifies the bootloader and the bootloader the app, a flipped image is refused | Burning the key digest on the P4: owner (HIL-2) |
| Flash encryption composed | partial | `boards/esp32p4-poe/sdkconfig.defaults` (release mode) | CI's `esp32-build` builds with it | Enabling it on the P4: owner (HIL-3), and release vs development mode |
| Partition table composed | done | `boards/esp32p4-poe/partitions.csv` (`tfw_plat`, `tfw_id`, `tfw_eeprom`, `otadata`, `tfw_auth`, `tfw_floor`, `ota_0`, `ota_1`) | CI's `esp32-build` builds the P4's; `make esp32-qemu-test` boots from the QEMU board's, the same layout; `test_board_esp32p4-poe` (`test_the_trailer_bound_is_16_mib_less_the_trailer`, the slot bound); `scripts/test_esp32_partitions.py` (each ESP32 board's `partitions.csv`); on silicon, the bench page's "HIL-0 on main's image" (the P4 booted from the table at `0x10000`) | — |
| OTA composed on `esp_ota`, the floor from layer 0's software record in `tfw_floor`, raised only by layer 0 after a verified confirm | partial | `src/hal/esp32/hal_ota.c`; `boot_l0.c` checks the `OTA_AUTH` authorization at reset | `test_esp_ota`, `test_esp_wire`; `test_esp_ota_mutate` (`hal_ota.c`'s OTA session under seeded mutation); `test_esp_app_ota` (the application linked as `mk/arch/esp32.mk` links it, over `hal_ota.c`: `RESET(1)` refused); `make esp32-qemu-test` steps 8–11 | The eFuse floor is off on this board; turning it on and each advance: owner (HIL-4) |
| Layer 0 verifies trailer v1 and the SUIT manifest with ES256 before the CDI (`docs/SPEC.md` row `ota`, item 23) | done | `boot/hal/esp32/l0_gate.c`, `verify_p256_rom.c` on the P4, `l0_crypto.c`, `l0_seal.py` | `test_boot_l0_esp32`, `test_boot_l0_esp32_rom`, `test_boot_p256_rom`; `test_boot_l0_gate_mutate` (`l0_gate.c` under seeded mutation: a slot with exactly the trailer's room, a trailer for another board); `make esp32-qemu-test` steps 2 and 6 | On silicon: the bench page's "Runs", "HIL-0 on main's image" and "Row 48: the wire over Ethernet on VLAN 101" (`../development/bench/esp32-p4.md`), layer 0 `verified` before the app ran; with no UDS burned, the CDI half is HIL-1's |
| The CDI is `HMAC(UDS, measurement)` from the eFuse UDS through the HMAC peripheral | partial | `boot_l0.c` (`derive_cdi`), handed off through `hal_handoff.c` | `make esp32-qemu-test` on the esp32c3 (CDI fingerprint against the host's HMAC); `test_esp_crypto_hmac_p256` (the provider takes only a CDI handed off for its tier, and not an all-zero one); `test_esp_handoff`, `test_esp_handoff_mutate` (`hal_handoff.c`, the application's side of the CDI handoff block in the RTC reserve) | Burning the P4's UDS: owner (HIL-1) |
| The DeviceID is ECDSA P-256, derived from the same UDS, never stored | done | `src/hal/esp32/crypto_hmac_p256.c` over `src/crypto/deviceid_p256.c` | `test_esp_crypto_hmac_p256` (the point and the ES256 signature of UDS `0x00..0x1f` are `test_deviceid_p256`'s literals, the key block the peripheral is asked for is the `HMAC_UP` one found, the DeviceID does not move with the measurement, no UDS or a refusing peripheral is `NOT_PROVISIONED`); `test_esp_hmac_p256_mutate` (`crypto_hmac_p256.c` under seeded mutation); `test_deviceid_p256`; `make esp32-qemu-test` (`wirecheck -deviceid`) | On silicon after HIL-1 |
| The evidence is TCG DICE through go-xkms device-attest-01 | partial | `mk/firmware.mk` links `src/caps/alias.c` and `csr.c` on the `hmac-p256` tier (`ATTEST_CERT`, `ATTEST_CSR`) | `test_esp_alias_hmac_p256` (the alias certificate's subject is the UDS's DeviceID, it verifies under it, notSecure clear; no UDS is `NOT_PROVISIONED`) | On silicon after HIL-1; the root type is slice 7 |
| The DS peripheral is not used; no RSA DeviceID | done | No DS source; `crypto_hmac_p256.c` | `test_board_esp32p4-poe` (`test_attest_is_on_with_the_p256_deviceid`) | — |
| No key leaves the part in the clear | done | `src/hal/esp32/prov_uds.c` burns the UDS read- and write-protected; the scalar is zeroed after each use (`crypto_hmac_p256.c`, `deviceid_p256.c`) | `test_provision_uds`; `test_esp_prov_uds_mutate` (`prov_uds.c` under seeded mutation); `test_esp_opsess` (the operator session's tag comes from the HMAC peripheral, and no UDS is no session); `test_deviceid_p256` (`test_signing_zeroes_the_scalar_and_the_rfc_state`); `make esp32-qemu-test` step 12 | The burn on the P4: owner (HIL-1) |
| The wire protocol over Ethernet | done | `src/hal/esp32/hal_eth.c` (EMAC and IP101, DHCP or a static address), `hal_uart.c` (TCP on port 21574) | `test_esp_wire`; `test_esp_eth_mutate`, `test_esp_eth_mutate_p4` (`hal_eth.c` under seeded mutation); `test_esp_wire_auth` (an operator grant belongs to the TCP connection that earned it); `make esp32-qemu-test` (`wirecheck` over the emulated Ethernet); `scripts/test_esp32_qemu_helpers.py`, `scripts/test_esp32_qemu_wait.py`, `scripts/test_esp32_qemu_constants.py` (the QEMU suite's helpers, its wait, and its copied firmware constants held to their source); `scripts/test_esp32_mk.py` (a static address is a dotted quad with no leading zero; both QEMU runs run, in order); on silicon, the bench page's "Runs" (IP101 link up, `wirecheck: ok` over tcp/21574) and "Row 48: the wire over Ethernet on VLAN 101" (a static address: PING, CAPS, SYS_INFO, ATTEST refused on the none tier) | — (ES256 `ATTEST` over the wire on the P4 waits on HIL-1) |
| The C6 stays off, its radio never enabled | done | `src/hal/esp32/hal_board.c` holds the C6 enable low | `test_board_esp32p4-poe` (`test_the_coprocessor_enable_is_gpio_54`); `test_esp_board` (against the P4's profile: driven low before it is an output, pulled down, held, never driven high; a refused step is `TFW_ERR_INTERNAL` and nothing after it runs); `test_esp_board_nocoproc_mutate` (a board with no co-processor: the bring-up touches no pin); `test_esp_selfcheck` (a high pad fails the check, the enable is left low and held); on silicon: GPIO 54's pad, read with its input buffer on and the output held low, reads 0 on the board after `hal_board.c` (`../development/bench/esp32-p4.md`, "Row 48: the HAL peripherals with no external wiring") | — (the C6's own `CHIP_PU` is not probed) |
| Per-architecture code only behind the HAL, the boot HAL and the board profiles | done | `src/hal/esp32/`, `boot/hal/esp32/`, `boards/esp32p4-poe/` | `make lint-conditionals`, `make lint-arch-leak` | — |
| Board id `0x80`, the first in the ESP32 range | done | `boards/esp32p4-poe/board_profile.h` | `test_board_esp32p4-poe` (`test_the_board_is_the_first_esp32_id`); `sdk/go/boardid_test.go` | — |

Two sentences of the row's text are not requirements on the code and have no
line: the P4 is "the first MCU onboarded beside the Raspberry Pi nodes", and
"the AVR gate (#7) is lifted for this row" (a decision about the order of work; the gate still holds the
other ESP32 parts, `../esp32/engineering.md`).

## Test strategy

The host tests pin the logic and `make esp32-qemu-test` runs the composed boot
chain on the emulated `esp32c3` and `esp32`. Neither proves anything on the P4.
Each bench step below needs the owner's written decision, because an eFuse
cannot be put back.

Every bench step first compares the chip, the flash and `espefuse summary`
with [the bench page](../development/bench/esp32-p4.md). Any difference stops
the run. The summary is recorded before and after.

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

## Remaining slices

Every slice below but 7 needs the bench P4; slices 2 to 6 also need the
owner's written decision first, because an eFuse cannot be put back. Each run
records `espefuse summary` before and after on
`../development/bench/esp32-p4.md`.

1. **The pin peripherals on silicon** (hardware, no eFuse): done. The bench
   page's "Row 48: the development key provisioned, then the self-check with
   the bus lines" records all eleven self-check lines, the `hal_bus.c` lines
   against no device included, with the eFuse summaries byte-identical. A
   check of a bus against a device needs one wired to the header, outside
   this row.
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
   `DIS_USB_JTAG` (design section 4); no file of this repository changes, the
   bench page records the summary. It may end all reflashing of the board.
7. **The root type for an on-die eFuse UDS** (another project): go-xkms item
   76, a root-type value in the DICE chain, done in go-xkms first; this
   repository then carries it in the alias certificate's evidence
   (`src/caps/alias.c`), proven by `test_alias` and go-xkms's verdict no
   longer `RootTypeUnreported` (row `dice-attestation`). The alias
   certificate's DiceTcbInfo `vendorInfo` carries the hardware root type on
   this tier (TBS 415 bytes, 520 for v2); go-xkms reports it only on the
   endorsed DeviceID path, where the hardware root type is asserted.

When slices 2 to 6 are run, the owner can mark the SPEC row shipped; slice 7
is shared with row `dice-attestation`.
