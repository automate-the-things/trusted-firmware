# ESP32-P4 port: design

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

Design status: PROPOSED. Issue: [#48](../../../../issues/48). ADR:
[`adr-esp-idf-integration.md`](adr-esp-idf-integration.md) ([#16](../../../../issues/16)).

The design of the ESP32-P4 HAL and boot-HAL port: the DeviceID, layer 0's
gate, OTA, provisioning, the operator session and the bench steps. The
requirements and their state are in
[`esp32-p4/engineering.md`](../esp32-p4/engineering.md).

## Sources and how they are cited

Each claim names its source: a path and a function, variable or section on
main. The repository holds no Espressif document. `docs/reference/` holds the
IETF, NIST and RFC texts only (`docs/reference/README.md`). An Espressif fact
names its ESP-IDF v5.5.5 page or file and is marked **(ESP-IDF, not in the
repo)**. TCG DICE and RFC 6979 are not in `docs/reference/` either, and are
marked where used. A fact the port has not yet exercised is marked **to
confirm**.

## 1. Inventory

### 1.1 Files of the port

| File | What it does |
|---|---|
| `mk/arch/esp32.mk` | Read only by an ESP32 board. Pins ESP-IDF `v5.5.5` (`ESP_IDF_VERSION`) and Espressif QEMU `esp_develop_9.2.2_20260417` (`ESP_QEMU_VERSION`). Names the tier (`ARCH_CRYPTO_TIERS := hmac-p256`), the OTA objects (`ARCH_OTA_SRCS`), the pulse backends (`ESP_PULSE ?= poll`, `ARCH_PULSE_SRCS_<backend>`) and the provisioning objects (`ARCH_PROV_SRCS_hmac-p256`). |
| `mk/arch/esp32-targets.mk` | `esp32-build` (see below) and `esp32-qemu-test`. |
| `mk/arch/esp32/CMakeLists.txt`, `main/CMakeLists.txt`, `main/Kconfig.projbuild`, `sdkconfig.defaults` | The ESP-IDF project (ADR decision 1, option 1c). One component registers exactly `TFW_SRCS`. `Kconfig.projbuild` carries `CONFIG_TFW_ETH_STATIC_IP`. `sdkconfig.defaults` turns on app rollback and puts the partition table at `0x10000`. |
| `boot/hal/esp32/bootloader_components/main/CMakeLists.txt`, `layer0.ld`, `layer0_p4.ld` | Layer 0's bootloader component and its linker placement. Sources: `boot_l0.c`, `l0_gate.c`, `l0_floor.c`, `l0_floor_store.c`, `boot_hal_esp32.c`, `flash_span.c`, `measure_esp32.c`, `l0_crypto.c`, the trailer, COSE, handoff, platform and policy files of `boot/`, the generated key slot, `src/core/suit.c`, the CRC, and the board's verify (`ESP_L0_VERIFY`). |
| `boot/hal/esp32/boot_l0.c` | Replaces `call_start_cpu0` (ADR decision 3, option 2c). Order: `bootloader_init`, the partition table, `settle_trial`, `bootloader_utility_get_selected_boot_partition`, `first_passing`, `bootloader_utility_load_boot_image`. `check_slot` runs `esp_image_verify`, reads the floor (`tfw_l0_floor_now`), runs `tfw_l0_gate`, holds the trailer's `image_version` to `data.secure_version` only under `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK`, and on a trial boot checks the activate authorization from `tfw_auth` (`tfw_l0_auth_read`, `tfw_l0_authorized`). Only a slot that passes is measured. `derive_cdi` computes `HMAC-SHA256(UDS, measurement)` through `ets_hmac_calculate_message` on the `HMAC_UP` key block. `first_passing` walks ESP-IDF's fallback order under the same gate; a refused slot is never loaded, and with none passing nothing runs. The handoff carries the trailer's `image_version` as the image version. |
| `boot/hal/esp32/l0_gate.c`, `l0_gate.h` | Layer 0's gate (section 2.2): `tfw_l0_gate`, `tfw_l0_authorized` (activate), `tfw_l0_confirmed` (confirm). |
| `boot/hal/esp32/l0_floor.c`, `l0_floor.h`, `l0_floor_store.c` | Layer 0's software floor: the two-copy record in `tfw_floor` (`tfw_l0_floor_parse`, `tfw_l0_floor_in_force`), read by `tfw_l0_floor_now` and raised by `tfw_l0_floor_commit` (section 2.3). |
| `boot/hal/esp32/verify_p256_rom.c`, `verify_digest_soft.c`, `l0_crypto.c`, `measure_esp32.c`, `flash_span.c` | The verify (`p256-rom`: the ROM's ECDSA; `p256-soft`: the digest entry beside `boot/verify/verify_p256_soft.c`), the bootloader SHA-256 under `suit.c`, the measurement hash, and the flash span read. |
| `boot/hal/esp32/l0_seal.py` | `keyslot` writes the key slot C file from the image key. `seal` appends trailer v1 and the SUIT envelope and re-signs for secure boot v2 (section 2.2). The harness also uses it for its mis-sealed images. |
| `boot/hal/esp32/boot_hal_esp32.c` | The boot HAL: flash read and page write on 4096-byte sectors, NVM on `tfw_plat`, the `tfw_auth` and `tfw_floor` records, the otadata write, the eFuse floor read, the handoff in RTC-retained memory, reset cause, jump and reset. |
| `src/hal/esp32/hal_sys.c` | `app_main` hosts the superloop in one FreeRTOS task; tick, reset, reset-cause decode (`TFW_RESET_SOFTWARE`, `TFW_RESET_PANIC`). |
| `src/hal/esp32/hal_eth.c`, `hal_uart.c` | The TCP byte link on port 21574 (`TFW_ESP_WIRE_PORT`) behind `tfw_hal_uart_*` (ADR decision 5); DHCP or the static address. |
| `src/hal/esp32/hal_gpio.c`, `hal_adc.c`, `hal_pwm.c`, `hal_tone.c`, `hal_bus.c` | The peripheral HAL on ESP-IDF's drivers (ADR decision 2). |
| `src/hal/esp32/hal_pulse_rmt.c`, `hal_pulse.c` | `PULSE_IN` and `PULSE_CAPTURE`. The board's `ESP_PULSE` picks one. `rmt` (the P4): the RMT receiver times the edges in hardware. `esp32-build` refuses `rmt` on the classic `esp32`. `poll` (the default and the QEMU board's): the pin read against `esp_timer`. |
| `src/hal/esp32/hal_eeprom.c` | The EEPROM capability on `tfw_eeprom`, sector read-modify-write (`tfw_esp_part_write`; ADR decision 6). |
| `src/hal/esp32/hal_handoff.c` | `tfw_hal_handoff_block`: the RTC-retained handoff to `src/core/handoff.c`. |
| `src/hal/esp32/hal_board.c`, `hal_selfcheck.c`, `hal_esp32.h`, `hal_types.h` | Board glue, the self-check, partition names; the C6 enable held low (ADR, Consequences). |
| `src/hal/esp32/crypto_hmac_p256.c` | The `hmac-p256` provider (section 2.1). `tfw_crypto_init` takes the CDI from the handoff (tier `SECURE_ELEMENT`) and derives the DeviceID (`deviceid_seed`, `deviceid_init`) through `src/crypto/deviceid_p256.c`. `tfw_crypto_algorithms` reports ECDSA P-256 once a UDS is found, and HMAC-SHA256 once a CDI is handed off. `tfw_crypto_sign` signs ES256 with RFC 6979 nonces; `tfw_crypto_pubkey` returns the 64-byte point; `tfw_crypto_verify_image` answers `UNSUPPORTED`. `tfw_crypto_random` takes the ADC1 lock (`BUSY` if held), turns the noise source on, calls `esp_fill_random` and turns it off. `tfw_crypto_verify_operator` is section 2.5. No DS. `tfw_id` is reserved and not read. |
| `src/hal/esp32/hal_ota.c` | The OTA session on `esp_ota` (section 2.3). |
| `src/hal/esp32/prov_uds.c` | The part HAL of `src/caps/provision_uds.c` in the `PROVISION=1` image (section 2.4): `tfw_prov_uds_random`, `tfw_prov_uds_burn`, `tfw_prov_uds_hmac`. |
| `boards/esp32p4-poe/` | `board_profile.h` (`TFW_BOARD_ID` `0x80`, SUIT class ids), `board.c`, `profile.mk` (`ESP_TARGET := esp32p4`, `BOARD_TIERS := hmac-p256`, `ESP_L0_VERIFY := p256-rom`, `ESP_PULSE := rmt`, `AUTH_SESSION`, the factory flash size and SHA-256), `partitions.csv` (below), `sdkconfig.defaults` (EMAC and IP101, 32 MB flash, flash encryption in release mode), `sdkconfig.hil0` (the HIL-0 overlay, section 4). |
| `boards/esp32-qemu/` | The QEMU board, `0x81`, for both machines (`ESP_TARGETS := esp32c3 esp32`; ADR decision 8), tiers `hmac-p256` and `none`, `ESP_L0_VERIFY := p256-soft`, `ESP_ANTI_ROLLBACK_TARGETS := esp32c3`, with `sdkconfig.defaults.esp32` for the Xtensa run. |
| `test/integration/esp32/qemu_test.py`, `wirecheck/` | The QEMU harness (section 1.2). Its steps are in the module docstring. A fixed UDS is pinned to its DeviceID point (`deviceid_point`). `provision_efuses` burns it as `HMAC_UP` in `BLOCK_KEY1`, with the secure boot digest, through QEMU's download mode. `release` seals OTA releases with `l0_seal.py`. `provisioning` and `read_back` run the `PROVISION=1` image. `wirecheck` drives `sdk/go` over the emulated Ethernet: CAPS, `ATTEST` against `-deviceid`, the EEPROM mark, `-ota`, `-activate`, `-confirm`, `-info`, `-genkey`, `-app-name`. |
| `test/unit/test_board_esp32p4-poe.c`, `test_board_esp32-qemu.c` | Host tests of the two board profiles. |
| `test/unit/test_esp_crypto_hmac_p256.c` | The provider over the mocks in `test/mock/esp32/`: the DeviceID point and ES256 signature pinned to `test_deviceid_p256`'s literals. |
| `test/unit/test_esp_board.c` | `hal_board.c` over the mock gpio driver: the C6 enable is driven low before it is an output, pulled down and held, never driven high, and a refused step stops the init. |
| `test/unit/test_esp_ota.c`, `test_esp_wire.c`, `test_esp_pulse_rmt.c`, `test_provision_uds.c`, `test_deviceid_p256.c`, `test/unit/boot/test_boot_l0_esp32.c`, `test_boot_p256_rom.c` | Host tests of the OTA session, the wire link, the RMT pulse, provisioning, the DeviceID derivation and layer 0's gate under both verifies. |
| The `esp32` stage of `build/docker/devcontainer/Dockerfile` | ESP-IDF v5.5.5 and Espressif QEMU, built by `make docker-image-esp32`. |
| CI jobs `esp32-build` and `esp32-qemu-test` (`.github/workflows/ci.yml`) | `esp32-build` runs `make esp32-build BOARD=esp32p4-poe` and link-only builds of the QEMU board. `esp32-qemu-test` runs `make esp32-qemu-test-<target> ESP_QEMU_PART=<part>` nightly, on manual dispatch, and in the merge queue when ESP32 paths change. |

**`esp32-build`** (`mk/arch/esp32-targets.mk`):

- generates the RSA-3072 secure boot v2 signing key in the build directory on first use;
- takes the ES256 image key from `ESP_IMAGE_KEY`. The default is
  `test/testdata/keys/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem`, which
  `ESP_PRODUCTION=1` refuses. A missing named key stops the build;
- writes the key slot (`l0_seal.py keyslot`) and pins the image key in
  `tfw_plat.bin` (`tfwprov --bake-eeprom`);
- under anti-rollback (`ESP_ANTI_ROLLBACK`, the target in the board's
  `ESP_ANTI_ROLLBACK_TARGETS`) refuses an `ESP_IMAGE_VERSION` above
  `ESP_SEC_VER_MAX` (16, the bits of the eFuse field) and sets
  `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK` and
  `CONFIG_BOOTLOADER_APP_SECURE_VERSION` from it;
- refuses `PROVISION=1` for a tier with no `ARCH_PROV_SRCS_<tier>`;
- applies the overlays in `ESP_SDKCONFIG_EXTRA`, runs `idf.py`, then
  `l0_seal.py seal ... --suit-emit` (`ESP_L0_SEAL`);
- writes `$(BUILD_DIR)/esp32/<board>-<target>-<tier>[-prov]/trusted-firmware.bin`
  with `tfw_plat.bin` beside it. `ESP_APP_EXAMPLE` builds an example
  application image as well.

**`partitions.csv`** (both boards up to the slots): `tfw_plat` (`0x40`) `0x11000`, one 4 KB
encrypted sector; `tfw_id` (`0x41`) `0x12000`; `tfw_eeprom` (`0x42`)
`0x13000`; `otadata` `0x14000`; `tfw_auth` (`0x43`) `0x16000`, one sector;
`tfw_floor` (`0x44`) `0x17000`, 8 KB; on the P4, `ota_0` `0x20000` and `ota_1`
`0x620000`, 6 MB each, in the first 16 MB of the 32 MB part. The QEMU board's
slots are `0x20000` and `0x200000`, `0x1E0000` each.

### 1.2 What `make esp32-qemu-test` proves

`esp32-qemu-test` runs `esp32-qemu-test-esp32c3` (`hmac-p256`, its
`PROVISION=1` image and the example application) and then
`esp32-qemu-test-esp32` (`none`). The secure boot key and the eFuse image are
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
  flipped, or, under anti-rollback, with a trailer version other than its
  `secure_version`;
- the example application image boots and reports its name
  (`wirecheck -app-name`);
- OTA: a tampered image fails at `OTA_END`; the image lands in the inactive
  slot only; `OTA_ACTIVATE` without `OTA_AUTH` is refused;
- on `esp32c3`: an activate authorized by another key is refused at reset and
  `ota_0` runs; an unconfirmed trial rolls back at its deadline; a confirmed
  release stays, with floor 2 in `tfw_floor` and QEMU's file-backed eFuse
  floor raised; a confirm by another key is refused;
- on `esp32`, layer 0's software floor refuses an image below it;
- on `esp32c3`, the `PROVISION=1` image (section 2.4) burns a UDS from the
  noise source, returns its DeviceID point, refuses a second burn, and the
  eFuse file read offline holds one protected `HMAC_UP` key that derives the
  point; the next normal boot attests under it.

It proves nothing on the P4 itself. The P4 image is built in CI and runs only
on the bench (section 4).

## 2. Design

### 2.1 The P-256 DeviceID on the P4

The algorithm is fixed: ECDSA P-256, ES256, on every board, as the ADR's decision 4
states; a DS-held RSA DeviceID (its option 3b) is rejected. The table compares where the private key
lives.

| | (a) Derived in software from the HMAC-peripheral UDS | (b) The P4's ECDSA peripheral, eFuse key | (c) Random P-256 key generated on the part, stored in the encrypted `tfw_id` partition |
|---|---|---|---|
| How | The HMAC peripheral computes `HMAC-SHA256(UDS, "tfw-deviceid-v1")` on the `HMAC_UP` key layer 0 uses. The result is reduced to a P-256 scalar as the element model does (`test/model/atecc608a.c`), and signing uses micro-ecc. The scalar is in SRAM only and zeroed after use. It does not depend on the measurement, so it survives every OTA. | A P-256 key in an eFuse key block with the ECDSA purpose, read-protected, used through ESP-IDF's ECDSA driver **(ESP-IDF, not in the repo: API Reference › Peripherals › ECDSA; to confirm: the purpose name, P-256 on revision v3.2, public-key export)**. | `PROV_GENKEY` generates a key and writes it to `tfw_id`, which flash encryption covers once marked `encrypted`. |
| No key leaves the part in the clear | Yes. A signed application can recompute it (ADR, Consequences, "A gap in the ESP32 HMAC model"). | Yes, the strongest, if the key is generated on the part. | Only with flash encryption on; QEMU runs without it. |
| Testable on QEMU `esp32c3` | **Yes.** QEMU models the C3's HMAC peripheral (ADR, "What the emulator offers"). | **No.** No QEMU machine models an ECDSA peripheral. Bench only. | Partly: generation and the wire, not the confidentiality. |
| DICE fit | DeviceID from the UDS through the device's own one-way function (TCG DICE Layering Architecture; not in the repo). | An independent hardware key, as on the ATECC608A (ADR, "The element-tier precedent"). | Element-tier shape, software-held. |
| RAM | One 32-byte scalar and micro-ecc's stack during a sign. | None of ours. | As (a). |
| eFuse use | **None new.** | One more key block, burned once, irreversibly. | None new; needs flash encryption's key block. |

**Decision: (a)** (`src/hal/esp32/crypto_hmac_p256.c`). It is the only option
QEMU can test. It costs no new eFuse and keeps the DeviceID stable across
updates. The derivation is one portable file, `src/crypto/deviceid_p256.c`
(label `TFW_DEVICEID_LABEL`), shared with the soft provider's `SOFT_ID=p256`
identity (`src/crypto/soft/id_p256.c`). ECDSA nonces come from RFC 6979
(`uECC_sign_deterministic`), so signing needs no entropy. Option (b) is a
later silicon-only hardening and an owner decision, because it burns a key
block and changes every enrolled DeviceID.

**DS is not used.** Secure boot v2's RSA is the ROM's and the bootloader's
(`esp_image_verify`), not DS. The `tfw_id` subtype `0x41` stays reserved and
is never reused.

**Tier and root type.** The provider reports P-256 in
`tfw_crypto_algorithms`, a 64-byte `PUBKEY` and an ES256 `SIGN`, so `ATTEST`
works with the P-256 alias template. The root is an on-die eFuse UDS, neither
the element nor the EEPROM soft root. The chain's root-type vocabulary is
go-xkms's (`docs/SPEC.md` row `dice-attestation`); a value for an on-die eFuse
UDS is a go-xkms seam question.

### 2.2 Layer 0: trailer v1 and the SUIT manifest inside the signed image

On the P4, tfw-boot is layer 0 in the second-stage bootloader (ADR decision
3). There are two signatures with two keys:

1. **Secure boot v2 (RSA-3072, ESP-IDF's).** The ROM verifies the bootloader;
   `esp_image_verify` in layer 0 verifies the app.
2. **Our ES256 gate.** Trailer v1 and the SUIT-subset manifest, inside the
   span secure boot v2 signs (`docs/SPEC.md` row `ota`;
   `docs/ota/adr-ota-image-format-and-trust.md` §1 "Composed vendor boot" and
   §2).

**Where the trailer sits.** ESP-IDF's app image is its segments, a checksum
and an appended SHA-256 (layer 0's measurement). The secure boot v2 signature
block follows at a 4 KB boundary, and the signed digest covers the `0xFF`
padding before it **(ESP-IDF, not in the repo: Security › Secure Boot v2,
"Signature Block Format"; `espsecure.py sign_data --version 2`;
`verify_secure_boot_signature`)**. `qemu_test.py` checks this on both
machines: a trailer byte flipped and not re-signed is refused.

`l0_seal.py seal` lays the image out as: image | SHA-256 | trailer v1 (128
bytes) | `u16` length | SUIT envelope | `0xFF` to the 4 KB boundary | signature
sector. ESP-IDF's `--secure-pad-v2` ends the SHA-256 on a 64 KB boundary,
which leaves no room. The seal grows that zero segment until the SHA-256 ends
16 bytes past a 4 KB boundary and recomputes the SHA-256. That leaves 4080
bytes for the trailer and the envelope, and moves the signature sector off
the 64 KB boundary **(to confirm on the bench: that nothing but the alignment
depends on it)**. The seal refuses an image whose last segment is not that
zero segment. The trailer's `image_len` runs up to the appended digest, so the
trailer's `measurement` equals `esp_image_metadata_t.image_digest`: the
measurement, the CDI and the trailer name the same 32 bytes. Layer 0 finds the
trailer from the segment headers `esp_image_verify` returned.

The `idf/` image under the build directory has no trailer; layer 0 refuses it.

**Where the envelope sits.** Right after the trailer: a `u16` little-endian
length, then that many bytes of SUIT envelope in the profile of
`src/core/suit.h`. A length of 0, above `TFW_SUIT_ENVELOPE_MAX` (320) or past
the room left, and erased flash's `0xFFFF`, are `TFW_ERR_RANGE` before a byte
is parsed. `l0_seal.py` builds the envelope with the board's `suit-emit`
(`mk/suit.mk`), so the vendor and class ids are the ones the gate compares.
The manifest names `image_digest`, `image_len` and the trailer's
`image_version` as its sequence number. The seal signs it ES256 with the image
key, as it signs the trailer.

**The order in layer 0** (`check_slot`), before
`bootloader_utility_load_boot_image`:

1. `esp_image_verify`: secure boot v2 and the image digest.
2. `tfw_boot_trailer_parse` right after the appended digest.
3. `tfw_boot_binding_permit` with `TFW_BOARD_ID` (`0x80` or `0x81`).
4. `tfw_boot_rollback_permit` against the floor in force (2.3).
5. The trailer's `measurement` against `image_digest`, constant-time
   (`tfw_boot_equal`).
6. The key pin: SHA-256 of the 64-byte image key slot against the hash in
   `tfw_plat`'s platform block, parsed with its CRC
   (`tfw_boot_platform_parse`). The gate hashes the slot itself because
   `tfw_boot_check_pubkey_pin` asks for a 32-byte key, which neither
   `p256-soft` nor the P4's ROM verify holds.
7. `tfw_boot_verify` (ES256) over the trailer's signed span.
8. `tfw_suit_gate` over the envelope: its signature with the same key, the
   vendor, the class id and the board id, the digest and size against the
   image and the trailer, and the sequence number against the trailer's
   `image_version`. Every boot, not only after an update.
9. Under anti-rollback, the trailer's `image_version` must equal
   `data.secure_version`.
10. On a trial boot, the `OTA_ACTIVATE` authorization (`tfw_l0_authorized`,
    2.3).
11. Only then `derive_cdi`. A refusal at any step hands off no tier, and the
    slot is never loaded; the next slot in ESP-IDF's fallback order is gated
    instead.

Steps 2 to 8 are `tfw_l0_gate`, with host tests in
`test/unit/boot/test_boot_l0_esp32.c`.

**Reused:** `boot/boot_image.c` (`tfw_boot_trailer_parse`,
`tfw_boot_binding_permit`, `tfw_boot_rollback_permit`), `boot/boot_cose.c`,
`boot/boot_handoff.c`, `boot/boot_platform.c`, `boot/boot_policy.c`'s
primitives, and `src/core/suit.c` (`tfw_suit_read`, `tfw_suit_gate`).
`boot/boot_policy.c`'s `tfw_boot_evaluate_at` is not used: it takes the
trailer at the fixed `TFW_BOOT_TRAILER_ADDR` and measures the image itself,
while the ESP32 trailer follows the image and ESP-IDF has measured it.
`l0_gate.c` calls the same primitives instead. The key slot is compiled from
the build's image key (`l0_seal.py keyslot`), since an RSA-signed bootloader
cannot be patched afterwards.

**The verify** is the board's `ESP_L0_VERIFY`:

- `p256-rom` (the P4): the ROM's ECDSA through ESP-IDF's `ets_ecdsa_verify`.
  `verify_p256_rom.c` reverses our big-endian X, Y, r and s into the
  little-endian halves the ROM reads. No micro-ecc is linked.
- `p256-soft` (the C3 and the ESP32, which have no ROM ECDSA):
  `boot/verify/verify_p256_soft.c` and `verify_digest_soft.c` over ESP-IDF's
  `micro-ecc` component.

Both verify the same signature over the same SHA-256, and
`test_boot_l0_esp32` runs the gate against each. The hash is the bootloader's
SHA-256 (`measure_esp32.c`, `l0_crypto.c`). On the P4, `layer0_p4.ld` places
the gate and the floor in `iram_loader_seg`.

**Cost.** The partition table is at `0x10000` for the larger bootloader (ADR
decision 6); the P4's bootloader starts at `0x2000`, so 56 KiB is the ceiling
before the table moves again. The bench page records the measured sizes
(`docs/development/bench/esp32-p4.md`, "Runs"). A move of the table shifts
`tfw_plat`, which is a reflash, not a migration. eFuse cost: none; the image
key's hash is pinned in `tfw_plat`, which flash encryption protects on the
board.

### 2.3 OTA on `esp_ota`

OTA composes ESP-IDF's (`docs/SPEC.md` row `ota`;
`docs/ota/adr-ota-image-format-and-trust.md` §7). ESP-IDF facts are from
**ESP-IDF v5.5.5, API Reference › System API › Over The Air Updates (OTA),
"App Rollback" and "Anti-rollback" (not in the repo)**. The session is
`src/hal/esp32/hal_ota.c`, chosen by `ARCH_OTA_SRCS`.

| Wire (`docs/ota/adr-ota-image-format-and-trust.md` §8) | On the P4 |
|---|---|
| `OTA_BEGIN` (`0x68`) | `esp_ota_begin` with `OTA_WITH_SEQUENTIAL_WRITES` on the next update partition, so the slot is erased sector by sector as data arrives. `TFW_ERR_BAD_STATE` while an image is pending, as on AVR. |
| `OTA_DATA` (`0x69`) | `esp_ota_write` in order; an out-of-order offset is refused. |
| `OTA_END` (`0x6A`) | `esp_ota_end`, which also runs ESP-IDF's image check, so a bad image can already fail here with the verify-failure status. |
| `OTA_STATUS` (`0x6B`) | The session's own counters. |
| `OTA_INFO` (`0x6C`) | Each slot's state and description. `floor` is the floor in force (`floor_now`); a floor that cannot be read answers an error, never 0. `ESP_OTA_IMG_PENDING_VERIFY` maps to `TRIAL`. `flags`: bit 0 fell back, bit 1 a trial layer 0 refused is still pending, bit 2 on trial. |
| `OTA_AUTH` (`0x6F`) | Holds the 64-byte ES256 signature (r‖s over the COSE_Sign1 Sig_structure, `boot/boot_cose.c`) for the next command only. |
| `OTA_ACTIVATE` (`0x6D`) | After `OTA_AUTH`, on an ended image and not on trial (`tfw_stage_authorize`): the application checks the trailer as layer 0 will (binding, the floor from `floor_now`, `image_len` and the measurement, and under anti-rollback `image_version` = `secure_version`), writes the `TFW_BOOT_AUTH_*` record (`include/tfw/boot.h`) to `tfw_auth` at offset 0, then `esp_ota_set_boot_partition`; mode 1 resets. At that reset layer 0 checks the record with the image key (2.2, step 10). Refused: the fallback boots the previous slot, and ESP-IDF marks the entry `ABORTED` at the next reset. |
| `OTA_CONFIRM` (`0x6E`) | After `OTA_AUTH`, on trial only: writes the confirm request (`TFW_BOOT_CONFIRM_*`: magic, the running image's measurement prefix, the signature, CRC16) to `tfw_auth` at offset 128 (`TFW_BOOT_AUTH_CONFIRM_AT`). It does not verify the signature, and the entry stays `PENDING_VERIFY`. |

**Why `tfw_auth` and not `tfw_plat`.** `tfw_plat` is read-only to the
application and is one 4 KB sector holding the image key's pin. The only flash
write, `tfw_esp_part_write`, erases and rewrites the whole sector, so a power
loss during an activate would lose the pin and layer 0 would refuse every
image. A torn `tfw_auth` loses only that activate's record: layer 0 refuses the
trial and the previous image boots.

**Trial boot and rollback.** With `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`, a
new slot boots once in `ESP_OTA_IMG_PENDING_VERIFY`. The trial deadline is the
application's, as on AVR; at the deadline the app resets. At that reset layer
0's `settle_trial` gates the trial slot again and verifies the confirm request
with the image key (`tfw_l0_confirmed`). If both pass it raises the software
floor (`tfw_l0_floor_commit`), writes the otadata entry `VALID`, then erases
`tfw_auth`. A cut after the floor write finishes at the next reset, so no
image is marked valid above a floor that did not rise. Otherwise layer 0
erases `tfw_auth` and writes neither the floor nor otadata, and ESP-IDF marks the entry aborted and boots the previous
slot. Layer 0 keeps `bootloader_utility_get_selected_boot_partition` as the
slot chooser, so the rollback state machine stays ESP-IDF's. No application
code raises a floor, and `esp_ota_mark_app_valid_cancel_rollback` is not
called.

**Anti-rollback.** The ESP32 floor is layer 0's software floor: a two-copy,
CRC-checked record in `tfw_floor` (`l0_floor.c`). Layer 0 reads it in
`check_slot`; the application reads it at `OTA_ACTIVATE` and `OTA_INFO`
(`floor_now`). Only layer 0 writes it, after it verifies a confirm. An
application on a partition table with no `tfw_floor` takes the eFuse secure
version instead. Both copies erased is a fresh device at floor 0; a record
that is otherwise lost boots nothing. It holds against a remote downgrade,
not against someone who can write the flash (`docs/ota/architecture.md`, "Where the
anti-rollback floor lives").

With `TFW_L0_FUSE_FLOOR` the floor in force is the higher of that record and
the eFuse secure version (`tfw_l0_floor_in_force`, `tfw_l0_fuse_floor_read`).
The flag is on only for a target in the board's `ESP_ANTI_ROLLBACK_TARGETS`:
today the `esp32c3` QEMU machine, where the eFuse is a file QEMU writes. There
the build sets `CONFIG_BOOTLOADER_APP_SECURE_VERSION` from `image_version`,
layer 0 refuses an image whose two values differ, and ESP-IDF advances the
eFuse when a confirmed image carries a higher secure version. **Each advance
burns eFuse bits and the supply is finite.** The P4 board does not turn it on:
its rollback and software floor run, its eFuse floor does not. Nothing is
burned on any chip before the first v1 production release candidate, and a
fuse simulation tier comes first (section 4).

**Geometry.** `esp_ota` owns the slot writes, so the AVR page and counter
widths never reach flash. `OTA_BEGIN`'s size and `OTA_DATA`'s offset are
little-endian u32 (`docs/ota/api.md`, "Wire"), so a 6 MB slot fits with no
wire change.

**`ARCH_UPDATE_REQUEST := arch`** (`mk/arch/esp32.mk`): no update request is
armed, and `RESET(1)` answers `UNSUPPORTED` (ADR, Consequences). Layer 0
never reads a boot request; on AVR, `RESET(1)` arms the one tfw-boot reads
(`tfw_update_request_arm`, `src/caps/sys.c`). On the ESP32 the update path is
`OTA_ACTIVATE` and ESP-IDF's otadata. `tfw_update_slots()` comes from
`hal_ota.c`.

### 2.4 Entropy and provisioning

1. **Entropy source.** The second-stage bootloader turns the noise source off
   before it jumps to the app **(ESP-IDF, not in the repo:
   `bootloader_utility.c`, `bootloader_random_disable()`)**, and
   `esp_fill_random` is true random only while a source runs. The P4 board
   runs no radio: the C6 is held in reset (ADR, Consequences, "The C6
   co-processor"). So each draw turns the source on for its own length:
   `bootloader_random_enable()`, then `esp_fill_random`, then
   `bootloader_random_disable()`. The call is unsafe while another driver
   holds the ADC, so the draw first takes the ADC1 lock
   (`adc_lock_try_acquire`), and a held lock answers `BUSY`, never a weaker
   draw. Both `tfw_prov_uds_random` (`prov_uds.c`) and `tfw_crypto_random`
   (`crypto_hmac_p256.c`) do this. With option (a) and RFC 6979 signing, the
   application needs entropy only for `AUTH_CHALLENGE` nonces.
2. **Who generates the UDS.** The UDS is the `HMAC_UP` key. A key burned from
   the host was in the clear on the host. On a real part the provisioning
   image (`PROVISION=1`, `hmac-p256`) generates 32 bytes under the source
   above and burns them with `esp_efuse_write_key` into a free block
   (`esp_efuse_find_unused_key_block`) with purpose `HMAC_UP`, read- and
   write-protected, and confirms both protections before it answers. No free
   block is `NO_SLOT`; a failed or unconfirmed burn is `CRYPTO`; a second
   `PROV_GENKEY` is `PROTECTED_REGION`.
3. **What the wire returns.** `PROV_GENKEY` returns the 64-byte DeviceID
   public key.
4. **Which key blocks.** One for the UDS; secure boot v2's digest block(s);
   flash encryption's key. No DS block. Option (b) would add one.
5. **The QEMU path keeps host-generated keys**, because the harness must
   compute the expected CDI and DeviceID. The on-part path is tested on QEMU
   for its wire and refusals, and for one fact that needs no knowledge of the
   UDS: the next normal boot's DeviceID is the point `PROV_GENKEY` returned.

### 2.5 The operator session, bound to the eFuse UDS

The ESP32-P4 operator session binds to a key in the P4 eFuse key storage, used
through the ECDSA or HMAC peripheral and never readable by software.

The session is `src/core/auth_session.c`. AUTH_RESPONSE carries an ES256
signature over `"tfw-auth-v1" || serial || nonce`, checked by
`tfw_crypto_verify_operator` against the operator public key in the platform
block (`TFW_BOOT_EE_O_OPERATOR_PUBKEY`, offset 68). On the P4 that key is in
flash, which a flash rewrite could replace, so the eFuse binds the key:

- **Binding tag** `HMAC-SHA256(UDS, "tfw-opsess-v1" || operator_pubkey)`
  (`operator_bind`), computed by the HMAC peripheral on the same `HMAC_UP`
  key block. The label separates it from `"tfw-deviceid-v1"`. No new key
  block and no burn.
- **Where it lives**: the platform block, offset 132, 32 bytes, under the
  block's CRC (`TFW_BOOT_EE_O_OPERATOR_BIND`). Every other tier leaves it zero
  and never reads it.
- **The check**: `tfw_crypto_verify_operator` recomputes the tag for the key
  it is handed, compares it with the stored one in constant time, and only
  then verifies the signature with micro-ecc. An unbound or rewritten key is
  `TFW_ERR_CRYPTO` before any curve arithmetic.
- **Never readable**: `esp_efuse_write_key` read-disables the `HMAC_UP` key
  block; only the HMAC peripheral uses it. No file in `src/hal/esp32` reads
  an eFuse key block.
- **The gap** is the one in 2.1: a signed application can ask the peripheral
  for the tag of any key. Secure boot keeps that application ours.
- **Which images**: the P4 board opts in (`BOARD_FEATURES_ON += AUTH_SESSION`
  in `boards/esp32p4-poe/profile.mk`). The QEMU C3 board keeps the open gate.
- **Provisioning the tag**: nothing writes it yet. Until it is written, the
  check refuses every operator key on the P4.

## 3. Hardware-in-the-loop on the bench P4

**Before any write:** read the chip id, flash id and `espefuse summary`, and
read the whole flash again. Compare them with
[`../development/bench/esp32-p4.md`](../development/bench/esp32-p4.md): the
flash SHA-256, and every security eFuse in its table (all unburned,
`KEY_PURPOSE_0`–`5` `USER`, `SECURE_VERSION` 0). Any difference stops the lane
and is reported; nothing is written over a state that is not the recorded
one. One device per lane, and no serials, MACs, addresses or host names in the
repository.

| Step | What it writes | Reversible | Decision |
|---|---|---|---|
| HIL-0 | Flash only: our bootloader, partition table at `0x10000`, `tfw_plat` with the image key pin, the app. Secure boot and flash encryption **off**, through the overlay `boards/esp32p4-poe/sdkconfig.hil0` in `ESP_SDKCONFIG_EXTRA` (the profile turns flash encryption on in release mode, `boards/esp32p4-poe/sdkconfig.defaults`). Layer 0's ES256 check still runs. | Yes: `make board-restore` | The lane's |
| HIL-1 | **Burns the UDS** into a key block, purpose `HMAC_UP`, read-protected. | No | **Owner** |
| HIL-1b | Option (b) only: **burns an ECDSA key block**. | No | **Owner** (not recommended now) |
| HIL-2 | **Enables secure boot v2**: burns the key digest and `SECURE_BOOT_EN`. From then on only a bootloader signed with that key boots; the factory bootloader is unsigned. | No, and it ends the flash restore (below) | **Owner** |
| HIL-3 | **Enables flash encryption**: burns its key and `SPI_BOOT_CRYPT_CNT`. Development mode allows reflashing plaintext a limited number of times; release mode forbids it (ADR, Consequences; profile comment). | No | **Owner**, and separately release vs development mode |
| HIL-4 | **Advances `SECURE_VERSION`** on a confirmed OTA. | No; finite bits | **Owner** (the release policy, 2.3) |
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
