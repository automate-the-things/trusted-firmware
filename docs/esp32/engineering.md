# ESP32 port — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

The integration ADR is in [multi-arch/](../multi-arch/)
([adr-esp-idf-integration.md](../multi-arch/adr-esp-idf-integration.md), #16);
the first part's design is in its own folder
([esp32-p4/architecture.md](../esp32-p4/architecture.md), #48). This page is the
row's requirements and status.

## Requirements

The `esp32` row of [SPEC.md](../SPEC.md) keeps one line and links here; this is
its text.

The ESP-IDF architecture port, for the Xtensa and RISC-V ESP32 parts, the
ESP32-P4 first (row `esp32-p4`, #23, implemented by #48), with an ADR for its
integration boundary and transport (#16). Per-architecture code lives only
behind the HAL, the boot HAL and the board profiles. The AVR gate (#7) is
lifted for the ESP32-P4; the other ESP32 parts start only once AVR has every
primitive and a proven physical end-to-end run (#7). The ADR (#16) is
accepted, implemented by #48.

## Row status

The requirements above, one by one, against
the code at the commit that last changed this table. Shipped: in the code and
pinned by a test. Partial: in the code on some paths, with the rest named. Not
yet: not in the code. The `esp32-p4` row is its own row and is not repeated
here.

| Requirement | Status | Implemented at | Pinned by |
|---|---|---|---|
| ESP-IDF architecture port: the firmware core over a HAL on ESP-IDF | shipped | `src/hal/esp32/`; `mk/arch/esp32.mk`; the image is `make esp32-build` (the `esp32-build` target in `mk/arch/esp32-targets.mk`), which hands `mk/firmware.mk`'s source list to the ESP-IDF project in `mk/arch/esp32/` | `scripts/test_esp32_port.py` (`ImageObjectList`, run by `make scripts-test`: every listed file exists, every HAL file is in an image, no other HAL or test file is, every `tfw_` function an image calls is defined in it, for each board, part and tier, and the `PROVISION=1` image); `test_esp_ota.c`, `test_esp_wire.c`; `make esp32-qemu-test` (the `esp32-qemu-test` target in `mk/arch/esp32-targets.mk`) in the `esp32-qemu-test` job of `.github/workflows/ci.yml`, in the merge queue when a change touches an ESP32 path, nightly, and on a push to main that has no merge-queue run, never on a PR |
| The boot HAL: layer 0 inside ESP-IDF's second-stage bootloader | shipped | `boot/hal/esp32/`; its object list in `boot/hal/esp32/bootloader_components/main/CMakeLists.txt`; the verify per board by `ESP_L0_VERIFY` (`p256-soft` on `boards/esp32-qemu`, `p256-rom` on `boards/esp32p4-poe`) | `scripts/test_esp32_port.py` (`LayerZeroObjectList`: every listed file exists, both verifies and every boot-HAL file are listed, every board names a known verify, every called function is defined with either verify); `test/unit/boot/test_boot_l0_esp32.c`, `test_boot_l0_esp32_mutate.c`, `test_boot_l0_floor.c` (the rollback floor's record; built twice, the second with the eFuse floor on), `test_boot_hal_esp32_mutate.c` (built twice by `mk/boot.mk`, the second as `test_boot_hal_esp32_mutate_p4`), `test_boot_measure_esp32.c`, `test_boot_measure_esp32_flash.c`; `make esp32-qemu-test` |
| Xtensa parts | partial | the `esp32` machine of `boards/esp32-qemu` (`ESP_TARGETS` in its `profile.mk`), `none` tier (`CRYPTO` in the same `profile.mk`): no HMAC peripheral, so no DICE identity | `ImageObjectList`'s `esp32` image; the `esp32` run of `make esp32-qemu-test`: secure boot, the wire, an OTA session, the `ATTEST` refusal; `make esp32-build` of the image in the `esp32-build` job of `.github/workflows/ci.yml`. No Xtensa board; the other parts wait on #7 (row below) |
| RISC-V parts | partial: the C3 on QEMU; the P4 is its own row | the `esp32c3` machine of `boards/esp32-qemu`, `hmac-p256` tier; `boards/esp32p4-poe` (row `esp32-p4`) | `ImageObjectList`'s `esp32c3`, `esp32c3` `PROVISION=1` and `esp32p4` images; the `esp32c3` run of `make esp32-qemu-test`: the CDI and P-256 DeviceID across reboots, ES256 `ATTEST`, an OTA session, provisioning, the operator session; `make esp32-build` of `esp32p4-poe` and of the two `esp32c3` images in the `esp32-build` job of `.github/workflows/ci.yml` |
| The ESP32-P4 first | in progress | row `esp32-p4`, #23, implemented by #48 | that row's tests; `test_board_esp32p4-poe.c` |
| An ADR for the integration boundary and transport, accepted | shipped | [adr-esp-idf-integration.md](../multi-arch/adr-esp-idf-integration.md) (#16), `Decision status: ACCEPTED` | — (a document) |
| Per-architecture code only behind the HAL, the boot HAL and the board profiles | shipped | ESP-IDF headers and names only in `src/hal/esp32/`, `boot/hal/esp32/`, `mk/arch/esp32/` and the ESP32 board directories | `make lint-arch-leak` (the `lint-arch-leak` target in `mk/host.mk`): no ESP-IDF include or name in `src/` (bar `src/third_party/`), `boot/`, `include/`, `tools/` or any other board, the file named; `scripts/test_esp32_port.py` (`EspIdfStaysBehindTheHal`: the target passes this tree and fails a planted leak of each header prefix and each name, naming the file); `make lint-conditionals` (the `lint-conditionals` target in `mk/host.mk`) |
| The HAL's own host tests | shipped | every `src/hal/esp32/*.c` (#180) | per file, wired in `mk/host.mk`: `test_esp_adc.c`, `test_esp_adc_mutate.c`, `test_esp_adc_nounit_mutate.c`, `test_esp_alias_hmac_p256.c`, `test_esp_board.c`, `test_esp_board_mutate.c`, `test_esp_board_nocoproc_mutate.c`, `test_esp_bus_mutate.c`, `test_esp_crypto_hmac_p256.c`, `test_esp_hmac_p256_mutate.c`, `test_esp_opsess.c`, `test_esp_eeprom_mutate.c`, `test_esp_hal_eeprom.c`, `test_esp_eth_mutate.c`, `test_esp_gpio_mutate.c`, `test_esp_pins.c`, `test_esp_handoff.c`, `test_esp_handoff_mutate.c`, `test_esp_ota.c`, `test_esp_ota_mutate.c`, `test_esp_app_ota.c`, `test_esp_wire.c`, `test_esp_wire_auth.c`, `test_esp_pulse_mutate.c`, `test_esp_pulse_rmt.c`, `test_esp_pwm_mutate.c`, `test_esp_selfcheck.c`, `test_esp_sys.c`, `test_esp_sys_mutate.c`, `test_esp_tone_mutate.c`, `test_esp_tone_mode_pulse.c`, `test_esp_uart_mutate.c`; and `test_esp_prov_uds_mutate.c` over `test/mock/esp32/prov/`: presence by the HMAC_UP block; the draw under ADC unit 1's lock with the entropy source on, busy refused; the burn, confirmation and each refusal; the HMAC key id; `test_efuse_sim_uds.c`: the UDS burn and the operator key's tag over the eFuse simulation of `test/mock/esp32/efuse_sim.c` |
| Boards are data | shipped | `boards/esp32-qemu/`, `boards/esp32p4-poe/`: `board.c`, `board_profile.h`, `profile.mk`; ids in the ESP32 range (0x80–0xBF), `esp32p4-poe` 0x80, `esp32-qemu` 0x81 | `test_board_esp32-qemu.c`, `test_board_esp32p4-poe.c`; `make board-sweep` (the `board-sweep` target in `mk/host.mk`) |
| The other ESP32 parts start only after the AVR gate (#7) | not yet, by rule | — | — |

Test paths are under `test/unit/` unless named.

### Remaining slices

Nothing in this row is left that runs on the host or on QEMU: the port, the
boot HAL, the leak gate and both QEMU machines are shipped. What remains needs
another row, hardware or the AVR gate (#7), in this order:

1. **The ESP32-P4 board** (row `esp32-p4`, #48; hardware): its own row, with
   its own slices in
   [esp32-p4/engineering.md](../esp32-p4/engineering.md#remaining-slices); it
   touches `boards/esp32p4-poe/`, `src/hal/esp32/` and `boot/hal/esp32/`,
   and is proven on the bench, not here. This row's "The ESP32-P4 first" line
   turns shipped when that row does.
2. **The AVR gate**: the owner records that AVR has every
   primitive and a proven physical end-to-end run, or lifts the gate for a
   named part as for the P4; no file of this tree changes, and this row's last
   line turns from "not yet, by rule" to open.
3. **A first Xtensa board** (after slice 2; hardware and an owner decision on
   the part): `boards/<board>/` (`board.c`, `board_profile.h`, `profile.mk`,
   `partitions.csv`, `sdkconfig.defaults`) with the next free id in
   0x80–0xBF, proven by a new `test/unit/test_board_<board>.c`,
   `ImageObjectList`'s and `LayerZeroObjectList`'s rows for the board, and
   `make board-sweep`. The original ESP32 has no HMAC peripheral, so the part
   decides the tier: `none` as on QEMU, or a part with one (ESP32-S2 or S3)
   for `hmac-p256`.
4. **A RISC-V board beyond QEMU and the P4** (after slice 2; hardware and an
   owner decision on the part): the same files and tests as slice 3, on the
   `hmac-p256` tier, with the identity proven on the board as the `esp32c3`
   run of `make esp32-qemu-test` proves it on QEMU.

## Test strategy

"Row status" names the test behind each requirement, and nothing is missing on
the host or on QEMU. The table lists only the cases that need a new board.
"Blocked" means the case waits for the AVR gate (#7) and the owner's choice of
part.

| Requirement | Tier | Existing test | Missing case | Pass condition |
|---|---|---|---|---|
| Xtensa and RISC-V parts, boards are data | host | `test/unit/test_board_esp32-qemu.c`: `test_the_board_is_the_second_esp32_id`, `test_every_pin_exists_on_both_machines_and_is_free_on_both`; `scripts/test_esp32_port.py`: `test_every_listed_file_exists`, `test_every_board_selects_a_known_verify` | blocked: `test/unit/test_board_<board>.c`, and the board's rows in `ImageObjectList` and `LayerZeroObjectList` | the id is the registered one, every pin exists on the part and is free; `make board-sweep` passes |
| Xtensa and RISC-V parts, layer 0 | bench | `test/unit/boot/test_boot_l0_esp32.c`: `test_a_bit_flipped_image_is_refused`, `test_an_image_below_the_floor_is_refused` | blocked: a good, a changed and an older image on the board | the good image boots; the other two are refused and the application does not start |
| RISC-V parts, identity (`hmac-p256` tier) | bench | `test/unit/test_esp_crypto_hmac_p256.c`: `test_the_deviceid_does_not_move_with_the_measurement`; `test/unit/test_esp_alias_hmac_p256.c`: `test_the_certificate_verifies_under_the_deviceid` | blocked: the identity checks of the `esp32c3` QEMU run, on the board; the UDS burn needs the owner's written decision | the DeviceID is the same after a reset, a cold start and a reflash; `ATTEST` verifies as ES256 |
| Xtensa parts, a part with no HMAC peripheral (`none` tier) | bench | the `esp32` run of `make esp32-qemu-test` | blocked: `ATTEST` on the board | the request is refused and `CAPS` reports the `none` tier |
| The HAL on silicon | bench | `test/unit/test_esp_adc.c`, `test/unit/test_esp_bus_mutate.c` (models) | blocked: ADC, I2C and SPI, which the QEMU machines do not model | a known voltage reads within the part's stated error; a known I2C and SPI device answers |

Flash encryption is off on QEMU, so it also has no emulated proof. Turning on
flash encryption or the ROM's secure boot on a board writes eFuses and needs the
owner's written decision. The ESP32-P4 has its own row and page.
