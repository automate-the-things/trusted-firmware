# ESP32-P4 port: design

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

Design status: PROPOSED. Issue: [#48](../../../../issues/48). ADR:
[`adr-esp-idf-integration.md`](../multi-arch/adr-esp-idf-integration.md) ([#16](../../../../issues/16)).

The design of the ESP32-P4 HAL and boot-HAL port: the DeviceID, layer 0's
gate, OTA, provisioning, the operator session and the bench steps. The
bench steps and the inventory of the port's files are in
[`engineering.md`](engineering.md), sections 3 and 1, beside the
requirements and their state.

## Sources and how they are cited

Each claim names its source: a path and a function, variable or section on
main. The repository holds no Espressif document. `docs/reference/` holds the
IETF, NIST and RFC texts only (`docs/reference/README.md`). An Espressif fact
names its ESP-IDF v5.5.5 page or file and is marked **(ESP-IDF, not in the
repo)**. TCG DICE and RFC 6979 are not in `docs/reference/` either, and are
marked where used. A fact the port has not yet exercised is marked **to
confirm**.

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
identity (`src/crypto/soft/id_p256.c`). ECDSA nonces are RFC 6979's, computed
in that file and handed to micro-ecc's `uECC_sign_with_k`, so signing needs no
entropy. Option (b) is a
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
5. The trailer's `image_len` against the image's length without its digest,
   and its `measurement` against `image_digest`, constant-time
   (`tfw_boot_equal`). Either mismatch is `TFW_ERR_CRYPTO`.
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
9. Under anti-rollback, `data.secure_version` must be no higher than the
   trailer's `image_version`, and no lower than the eFuse
   (`tfw_l0_secure_version_check`, 2.3).
10. On a trial boot, the `OTA_ACTIVATE` authorization (`tfw_l0_authorized`,
    2.3).
11. Only then `derive_cdi`. A refusal at any step hands off no tier, and the
    slot is never loaded; the next slot in ESP-IDF's fallback order is gated
    instead.

Between steps 1 and 2, `check_slot` refuses an image with no appended digest,
and refuses the slot when the floor cannot be read (2.3), so neither reaches
the trailer.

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
before the table moves again. The bench page records the HIL-0 bootloader's
size (`docs/development/bench/esp32-p4.md`, "Rules for a run"). A move of the table shifts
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
| `OTA_BEGIN` (`0x68`) | `esp_ota_begin` with `OTA_WITH_SEQUENTIAL_WRITES` on the next update partition, so the slot is erased sector by sector as data arrives. `TFW_ERR_BAD_STATE` while the running image is on trial, while an activation waits for its reset (`tfw_stage_install_pending`), and once `TFW_OTA_BEGIN_BUDGET` BEGINs are spent; a reset or a successful activate refills the budget. |
| `OTA_DATA` (`0x69`) | `esp_ota_write` in order; an out-of-order offset is refused. |
| `OTA_END` (`0x6A`) | `esp_ota_end`, which also runs ESP-IDF's image check, so a bad image can already fail here with the verify-failure status. |
| `OTA_STATUS` (`0x6B`) | The session's own counters. |
| `OTA_INFO` (`0x6C`) | Each slot's state and description; `image_version` is the slot's trailer's. `floor` is the floor in force (`floor_now`); a floor that cannot be read answers an error, never 0. `ESP_OTA_IMG_PENDING_VERIFY` maps to `TRIAL`. `flags`: bit 0 fell back, bit 1 a trial layer 0 refused is still pending, bit 2 on trial. |
| `OTA_AUTH` (`0x6F`) | Holds the 64-byte ES256 signature (r‖s over the COSE_Sign1 Sig_structure, `boot/boot_cose.c`) for the next command only. |
| `OTA_ACTIVATE` (`0x6D`) | After `OTA_AUTH`, on an ended image and not on trial (`tfw_stage_authorize`): the application checks the trailer as layer 0 will (binding, the floor from `floor_now`, `image_len` and the measurement, and under anti-rollback the `secure_version` as in 2.2, step 9). `check_staged` also answers `TFW_ERR_RANGE` for an image or trailer that ends past the bytes this session uploaded, for an `image_version` more than `TFW_BOOT_FLOOR_MAX_STEP` above the `tfw_floor` record, which no confirm could settle, and, under anti-rollback, for a `secure_version` above 16; on a table with no `tfw_floor`, anti-rollback also needs the two versions equal (`TFW_ERR_PROTECTED_REGION`). It then blanks any earlier confirm request, writes the `TFW_BOOT_AUTH_*` record (`include/tfw/boot.h`) to `tfw_auth` at offset 0, then `esp_ota_set_boot_partition`; mode 1 resets. While that activation is pending, the same command with no new `OTA_AUTH` is a retry that answers success and changes nothing; any other is `TFW_ERR_BAD_STATE`. At that reset layer 0 checks the record with the image key (2.2, step 10). Refused: the fallback boots the previous slot, and ESP-IDF marks the entry `ABORTED` at the next reset. |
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
erases `tfw_auth` and writes neither the floor nor otadata, and ESP-IDF marks
the entry aborted and boots the previous slot. One case keeps the trial open: a floor that was written but could not be
read back twice (`TFW_L0_FLOOR_UNVERIFIED`) may have risen, and the previous
slot may then be below it. Layer 0 leaves `tfw_auth` and the entry as they
are and resets, and the next boot settles the trial against the floor
actually stored. Layer 0 keeps `bootloader_utility_get_selected_boot_partition` as the
slot chooser, so the rollback state machine stays ESP-IDF's. No application
code raises a floor, and `esp_ota_mark_app_valid_cancel_rollback` is not
called.

**Anti-rollback.** The ESP32 floor is layer 0's software floor: a two-copy,
CRC-checked record in `tfw_floor` (`l0_floor.c`); the higher valid copy is the
floor. Layer 0 reads it in
`check_slot`; the application reads it at `OTA_ACTIVATE` and `OTA_INFO`
(`floor_now`). Only layer 0 writes it, after it verifies a confirm. An
application on a partition table with no `tfw_floor` takes the eFuse secure
version instead. Both copies erased is a fresh device at floor 0, and so is
one erased beside one damaged, which only a power cut in the first raise
leaves. With both copies damaged layer 0 refuses every slot; the recovery is a
serial erase of the partition ([ota/user.md](../ota/user.md#the-esp32-floor)).
The floor holds against a remote downgrade,
not against someone who can write the flash (`docs/ota/architecture.md`, "Where the
anti-rollback floor lives").

With `TFW_L0_FUSE_FLOOR` the eFuse secure version is a second floor, for the
image's `secure_version` alone (`tfw_l0_secure_version_check`,
`tfw_l0_fuse_floor_read`); the record stays the floor for `image_version`.
The flag is on only for a target in the board's `ESP_ANTI_ROLLBACK_TARGETS`:
today the `esp32c3` QEMU machine, where the eFuse is a file QEMU writes. There
the build sets `CONFIG_BOOTLOADER_APP_SECURE_VERSION` from
`ESP_SECURE_VERSION`, layer 0 refuses an image whose `secure_version` is above
its trailer's `image_version`, and ESP-IDF advances the eFuse when a confirmed
image carries a higher secure version. A release that keeps the number burns
nothing; only one that closes a security hole raises it. **Each advance
burns eFuse bits and the supply is finite.** The P4 board does not turn it on:
its rollback and software floor run, its eFuse floor does not. Nothing is
burned on any chip before the first v1 production release candidate. The host's
fuse simulation (`test/mock/esp32/efuse_sim.c`) runs the UDS burn
(`test_efuse_sim_uds`) and layer 0's reads of the secure version
(`test_boot_hal_esp32_fuse`); what stays for the bench is in [`engineering.md`](engineering.md), section 3.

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
   public key, and `PROV_PUBKEY` returns it again at any later time. When the
   burn succeeds but the operator key cannot be bound (2.5), `PROV_GENKEY`
   answers that failure and no point; the burn stands, and `PROV_PUBKEY`
   reads the point.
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
- **Provisioning the tag**: the provisioning image writes it, on the part. The
  operator key is baked into the platform block (`tfwprov --bake-eeprom
  --operator-pubkey`) with the tag's 32 bytes zero. A `PROVISION=1` image of
  this tier then binds the key: right after `PROV_GENKEY` has burned the UDS,
  and at every start on a part that has one, it reads the block, and when the
  block is valid, holds an operator key and does not hold that key's tag, it
  asks the HMAC peripheral for the tag and writes the block back with the tag
  and a new CRC, every other byte unchanged. A block that is not valid, or
  holds no operator key, is left alone. A new operator key is bound the same
  way: bake the block, start the provisioning image once, then flash the
  production image. No wire command writes the tag, and no production image can:
  it would bind any key someone wrote into flash. The decision is
  `tfw_prov_uds_bind_operator` (`src/caps/provision_uds.c`); the write and the
  call at start are `src/hal/esp32/prov_bind.c`.

### 2.6 Version 3 of the claims set

`make esp32-build ALIAS_UCCS_V3=1` builds an image whose alias certificate names
its layers ([the layers' design](../manifest-device-layers/engineering.md)). Only
the `hmac-p256` tier takes it: the `none` tier links no alias certificate
builder, and the build refuses it.

- **`"fw"`** is the measurement layer 0 hands over (2.2): the SHA-256 the sealed
  image carries, which is also the trailer's `measurement`. The build reads it
  back from the sealed image into the reference CoSWID, `trusted-firmware.coswid`
  beside `trusted-firmware.bin`.
- **A build directory of its own**, `-uccs-v3` after the tier in its name, so the
  image and its reference never replace a version-1 build's.
- **Two generated headers** in that directory's `alias-v3/`, which the component
  gets through `TFW_ALIAS_V3_DIR`: `alias_v3_layout.h`, from the version and the
  layer set, and `alias_v3_id.h`, with the tag-id, read by
  `src/caps/alias_tmpl_v3.c` alone. The template header reaches the component
  through `TFW_DEFS`. A build without the switch is given none of these.
- **The order**: the layout header, `idf.py reconfigure`, the tag-id over what
  that configured, `idf.py build`, the seal, the reference. An application that
  names no `APP_EVIDENCE_REF` is refused before `idf.py` runs, and a build that
  fails leaves no reference.

`make esp32-qemu-test` boots the example application built this way on the
esp32c3 and holds `ATTEST_CERT` to the reference (`qemu_test.py`, step 7b). On
the P4 the same steps run with its own toolchain and ROM verify; its
certificate has not been read from a board **(to confirm on the bench)**.
