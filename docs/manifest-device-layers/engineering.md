# Per-layer device evidence — Engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Feature: `manifest-device-layers` · Issue #1555 · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

SPEC row `manifest-device-layers` (status `in progress`): the device's evidence,
the UCCS claims set the alias mint emits, names each measured layer of the
device (the boot stage, the firmware, the application, and any further layer
the board has) with its measurement, and the type of the device's hardware
root, so a Verifier appraises each layer on its own. go-xkms's
`hardware-root-endorsement` row waits on it; go-xkms owns the appraisal, this
project owns the claims.

The layout is decided in [the claims-layout ADR](adr-claims-layout.md):
version 3 of the claims set, below. An image built
with `ALIAS_UCCS_V3=1` mints version 3, with `"fw"` and `"app"` as layers of
their own and the root as oemid and hwmodel; under TF-M the secure image is the
layer `"s"`. No image names a boot stage, because no platform hands its hash
over. This page maps the row to the code and names what is left.

## What the evidence carries

Paths are from the repository root.

### The claims set

Three versions, each built by the alias mint at `ATTEST_CERT`:

- **Version 1**, the default. `TFW_UCCS_LEN` 151 bytes (`src/caps/uccs.h`),
  built by `tfw_uccs_encode` (`src/caps/uccs.c`) for the version-1
  certificate template (`src/caps/alias_tmpl_v1.c`). Claims: nonce (10),
  ueid (256), measurements (273). Pinned byte for byte by `TFWV_UCCS`
  (`testdata/uccs_vectors.h`) in `test/unit/test_uccs.c`.
- **Version 2**, on `HSM=1` images built without `ALIAS_UCCS_V3=1`. `TFW_UCCS_V2_LEN` 252 bytes,
  `TFW_UCCS_VERSION` 2 (`src/caps/uccs_v2.h`), built by `tfw_uccs_encode_v2`
  (`src/caps/uccs_v2.c`) for `src/caps/alias_tmpl_v2.c`. Version 1's claims
  plus eat_profile (265) and submods (266), whose one entry `"a6"` is the
  Detached Submodule Digest of the security-event record. Pinned by
  `TFWV_UCCS_V2` in `test/unit/test_uccs_v2.c`.
- **Version 3**, chosen with `ALIAS_UCCS_V3=1` (`mk/firmware.mk`; off by
  default, and no board profile sets it). Built by `tfw_uccs_encode_v3`
  (`src/caps/uccs_v3.c`) for `src/caps/alias_tmpl_v3.c`. Claims: eat_nonce
  (10), ueid (256), oemid (258, the Private Enterprise Number 29377 as a CBOR
  unsigned integer, `TFW_UCCS_V3_OEMID_PEN`), hwmodel (259, 3 bytes from
  `tfw_alias_hwmodel`: go-xkms's board number `TFW_HWMODEL_BOARD`, big-endian,
  then the crypto tier, per the go-xkms EAT profile section 3) and measurements (273):
  one CoSWID whose evidence file item holds one file-entry per layer, `"fw"`
  always, `"app"` when the image links an application, and `"s"` when the secure
  side under TF-M writes the set ("The secure side's layer"). An image with no
  application has no `"app"` entry. An application that supplies no evidence
  (it is not running, or `tfw_app_evidence` failed) keeps its entry, with 32
  zero bytes. The CoSWID's `tag-id` is the image's own and its
  `software-version` (13) is the image's `VERSION`; the build writes both to
  `alias_v3_id.h`. eat_profile is not
  written yet: the go-xkms EAT profile names its identifier (section 1) and
  requires the claim (section 5), but refuses this set's software-version
  (below). Pinned by `TFWV_UCCS_V3_FW`
  (170 bytes) and `TFWV_UCCS_V3_FW_APP` (215 bytes) in
  `test/unit/test_uccs_v3.c`, both with the 5-character version `0.5.1`; the
  certificate and CSR forms in
  `test/unit/test_alias_v3_forms.c` and `test/unit/test_csr_v3.c`.
  On an `HSM=1` image the set also carries submods (266), version 2's `"a6"`:
  the digest of the security-event record, which the mint takes once per
  certificate (`tfw_alias_tmpl_take` in `src/caps/alias_tmpl_v3.c`). Pinned by
  `TFWV_UCCS_V3_FW_HSM` (213 bytes) and `TFWV_UCCS_V3_FW_APP_HSM` (258 bytes),
  and their certificates by `TFWV_ALIAS_V3_FW_HSM_CERT` and
  `TFWV_ALIAS_V3_FW_APP_HSM_CERT`. The build names the layer set's numbers:
  `src/caps/alias_tmpl_v3.h`, or `alias_tmpl_v3_app.h` with an application,
  and the `_hsm` counterpart of each with the record.
  `mk/firmware.mk` refuses `ALIAS_UCCS_V3=1` with `TZ=1` and with a tier that
  links no alias certificate builder, and `make tz-firmware` and `tz-size-check`
  refuse it too: that split has no claims set.

Each length is a constant per image, not a bound: the certificate template
bakes the DER lengths around the extension into flash. Versions 1 and 2 stay
at or under 255 bytes (`src/caps/uccs.h`, `src/caps/uccs_v2.h`); version 3's
length is a `uint16_t` (`TFW_UCCS_V3_LEN` in `src/caps/uccs_v3.h`), set by the
image's layers and the length of its version.

### The reference CoSWID

`make firmware` with `ALIAS_UCCS_V3=1` writes the image's reference CoSWID
beside it, `<image>.coswid`, and `make coswid-ref` writes it on its own
(`mk/release.mk`, `scripts/ref_coswid.py`). It carries the evidence's `tag-id`
and `software-version`, and one payload file-entry per layer. The `"app"`
digest is `APP_EVIDENCE_REF`, 64 hex digits the application's `app.mk` names;
an image whose application names none is refused, because its reference would
lack a layer the evidence has. Version 1 and 2 images have no reference CoSWID.

Under TF-M the secure and the non-secure image are updated apart, so each has a
reference CoSWID of its own, written with the image and released with it. The
secure image's lists `"s"` and has the evidence's `tag-id` and
`software-version`: the partition that writes the evidence is in that image. The
non-secure image's lists `"fw"`, and `"app"` when it links an application, under
a `tag-id` and a version of its own, which no evidence carries. A release of one
image writes one new reference and leaves the other as it is.

| Image | Built by, with `ALIAS_UCCS_V3=1` | Its reference |
|---|---|---|
| Secure | `make tfm-secure` or `make tfm-secure-dev` | `build/bin/tfm_s.coswid` under `TFM_WORK` |
| Non-secure, for the first slot | `make tfm-ns-image` | `tfw_ns.coswid` under `TFM_NS_OUT` |
| Non-secure, as an update | `make tfm-ota-image` | `tfw_ns_update.coswid` under `TFM_NS_OUT` |

`make tfm-secure` and `make tfm-secure-dev` also build the images a board's
`TFM_NS_ROWS` names, through `make tfm-ns-image`. The reference of each is
`tfw_ns.coswid` in `TFM_WORK/tfw-ns-<row>`, beside the signed image.

Each digest is the hash in the signed image, which `scripts/ref_coswid.py`
recomputes over the image's bytes; it refuses an image whose hash does not match
them. `make coswid-ref` is refused under `TFM_NS=1`, because it hashes the HEX
and the evidence has the signed image's hash. Each `tag-id` is drawn over its own
image's build inputs. BL2 is configured and built with the secure image, so its
inputs are in the secure image's.

### The secure side's layer

Under TF-M the DICE partition in the secure image mints the certificate, and the
non-secure image mints none. So the images that carry `"s"` are the secure
images built with `ALIAS_UCCS_V3=1`, of `stm32h573i-dk` and of `mps2-an505` (on
TF-M's `mps2/an521` platform):

- `make tfm-secure-dev`, the development build, mints it now;
- `make tfm-secure` holds the same code, and its partition mints nothing until
  the device is provisioned (row `device-provisioning`).

`"s"` is the secure image's own hash and `"fw"` the non-secure image's, both from
BL2's boot record ("MCUboot's measurements under TF-M"). A record that lacks
either hash, or holds one of another length, mints no certificate: neither layer
is ever sent as zeros. There is no `"app"`, because an application runs on the
non-secure side and its evidence does not reach the partition.

The layer set's numbers are `src/caps/alias_tmpl_v3_s.h`. It is pinned by
`TFWV_UCCS_V3_FW_S` (213 bytes) and its certificate by
`TFWV_ALIAS_V3_FW_S_CERT`. `TFWV_UCCS_V3_FW_APP_S` (257 bytes) pins the
encoding of all three names; no image emits that set. Without
`ALIAS_UCCS_V3=1` the partition mints version 1, whose one measurement is the
non-secure image's.

### Layer by layer

| Layer | Versions 1 and 2 | Version 3 |
|---|---|---|
| Boot stage (tfw-boot, ESP32 layer 0, the vendor ROM/secure boot) | absent | absent: no platform hands its hash over (next section) |
| Firmware | the 32-byte SHA-256 in claim 273's one file `"app"`, only when no application supplies evidence | its own file-entry `"fw"` |
| Application | `tfw_app_evidence` (`src/core/app_runner.c`) replaces the firmware hash in the same file | its own file-entry `"app"`; no entry when the image links no application, 32 zero bytes when the application supplies no evidence |
| Secure side under TF-M | absent | its own file-entry `"s"` |
| Further layers (M7 on i.MX 95, OP-TEE TA) | absent | absent: the platform that starts them reports them |
| Security-event record (A6), on `HSM=1` images | version 2 only: submods `"a6"` | submods `"a6"` |

In versions 1 and 2 the firmware and the application share one file under one
name, so a Verifier cannot tell from the claims set which of the two the 32
bytes are. Version 3 names each.

### The boot stage, per platform

An image names `"boot"` only where something that ran before the boot stage
took its hash and handed it over. A stage never measures itself: a changed
stage would report the hash it was meant to have.

| Platform | Boot stage | What runs before it | Hands over the boot stage's hash | Where it shows |
|---|---|---|---|---|
| AVR | tfw-boot | nothing: with `BOOTRST` programmed, reset enters the boot section | no | `docs/secure-boot/architecture.md`, `boot/hal/avr/boot_start_avr.S` |
| Cortex-M, default build | tfw-boot | the chip's boot ROM on the RP2350 (it reads an IMAGE_DEF block with no signature and no hash), the MCXN947 and the STM32H573; for the other boards no page here names a stage | no: the hand-off block has no field for it | `docs/boards/rp2350-pico2w.md`, `docs/boards/frdm-mcxn947.md`, `docs/multi-arch/adr-stm32h573i-dk-onboarding.md`, `include/tfw/boot.h` |
| ESP32 | layer 0, inside ESP-IDF's second-stage bootloader | the chip's ROM, which verifies that bootloader under secure boot v2 | no: layer 0 measures the application image, and the hand-off block has no field for its own hash | `docs/esp32-p4/engineering.md`, `boot/hal/esp32/boot_l0.c` |
| Cortex-M under TF-M (`TFM_NS=1`) | MCUboot (BL2) | on the STM32H573, ST's boot ROM; the TF-M build here adds no stage before BL2 | no: BL2's boot record is about the images it boots, not BL2 | `scripts/tfm-build.sh`, `docs/plans/608.md` |
| i.MX 95 M7 | none of ours: the boot ROM and the EdgeLock enclave authenticate the container (AHAB), and the System Manager starts the M7 | — | no: nothing fills the hand-off block | `docs/imx95/architecture.md`, `boards/frdm-imx95-m7/board_profile.h` |

tfw-boot and the ESP32's layer 0 leave the same hand-off block
(`include/tfw/boot.h`). Its one measurement is the application image's, which
is the `"fw"` layer.

So no layer set names `"boot"`, and two tests hold that:
`test_no_layer_set_names_boot_without_a_hand_over` in
`test/unit/test_uccs_v3.c` for the claims set, and `scripts/board-check.py`
for the board profiles, which refuses a `LAYER_BOOT` define or a `boot` in a
`LAYERS` list.

A port whose earlier stage does hand a hash over adds the field
`TFW_BOOT_HO_BOOT_MEASUREMENT` to the hand-off block, which is what
`board-check.py` looks for, then `"boot"` to its layer set, and a vector for
that set.

### MCUboot's measurements under TF-M

A layer's digest is the hash of the image itself: the SHA-256 MCUboot (BL2)
verified the image by, over its header, its body and its protected TLVs, which
the signed image carries in its `IMAGE_TLV_SHA256` (0x10). The DICE partition
takes it from BL2's boot record, as TF-M's Initial Attestation service returns
it. This is read from the sources at the pins in `scripts/tfm-pins.sh`.
`scripts/tfm-build.sh` turns the service on in every build, because the
partition's manifest names it as a dependency. The read is tested on the host, on
tokens of the shape TF-M's sources write, and under TF-M on QEMU `mps2-an521`.

| Way | Answer | Where, in TF-M's source |
|---|---|---|
| `tfm_core_get_boot_data()`, the boot data the secure partition manager hands to a partition | refused with `PSA_ERROR_INVALID_ARGUMENT` | `secure_fw/spm/core/tfm_boot_data.c`: `access_policy_table` is a constant list of `TFM_SP_INITIAL_ATTESTATION`, `TFM_SP_FWU`, `TFM_SP_MEASURED_BOOT` and `TFM_SP_DPE`, and `tfm_core_check_boot_data_access_policy` refuses every other partition. Adding ours is a patch to TF-M |
| `psa_initial_attest_get_token()`, the service `TFM_ATTESTATION_SERVICE` | **taken.** Allowed to a partition that lists the service in its manifest's `dependencies`. The token's software components (claim -75006 in TF-M's default token profile, `PSA_IOT_1`) hold one map per image: `measurement-type` (1) `SPE` or `NSPE`, `measurement-value` (2) the image hash, `measurement-desc` (6) its algorithm | `secure_fw/spm/core/spm_ipc.c`: `tfm_spm_check_authorization`; `secure_fw/partitions/initial_attestation/attest_boot_data.c`: `attest_encode_sw_components_array`; in MCUboot, `boot/bootutil/src/boot_record.c`: `boot_save_boot_status` |
| `tfm_measured_boot_read_measurement()`, the service `TFM_MEASURED_BOOT` | not taken: it returns a register, not an image hash (below). Allowed to a partition that lists the service in its manifest's `dependencies` | `secure_fw/spm/core/spm_ipc.c`: `tfm_spm_check_authorization`; in tf-m-extras, `partitions/measured_boot/measured_boot.c`: `is_read_access_prohibited` refuses no slot |
| `psa_fwu_query()`, the Firmware Update service | no measurement of a running image: `candidate_digest` is the staged one's | `secure_fw/partitions/firmware_update/bootloader/mcuboot/tfm_mcuboot_fwu.c`: `get_second_image_digest` |

Why the token and not the Measured Boot service:

- **The value is the image's hash.** RFC 9783 section 4.4.1.2 defines
  `measurement-value` as a hash of the software component, and RFC 9393
  sections 2.9.1 and 2.9.2 define a `file-entry`'s `hash` the same way. The
  Measured Boot service extends a slot that starts as zeros, so it returns
  `SHA-256(32 zero bytes || image hash)`: a register's value. No digest of a
  layer ever holds one.
- **Nothing changes the record after boot.** The attestation service copies
  BL2's records once, when it starts, and has no call that writes them.

What binds the partition and the build:

- **The service answers our partition only.** The build sets
  `non_secure_clients` to false in a copy of the pinned manifest, which it hands
  to TF-M through `TFM_MANIFEST_LIST`. TF-M's tree is not patched. The build
  stops when the pinned manifest does not have exactly that one field to change.
- **The token is not evidence.** The partition asks for it once at start, over a
  fixed challenge, reads the two components and clears the buffer. It never
  leaves the partition, no reply carries it, and no Verifier is given its key.
  The one evidence is the DICE evidence.
- **The token's key is the device's own.** TF-M needs an Initial Attestation Key
  to make a token. At the pin it reads that key through the platform's one-time
  storage in both of its forms, `COSE_Sign1` and `COSE_Mac0`
  (`platform/ext/common/template/crypto_keys.c`: `tfm_plat_get_iak`); it derives
  neither from the hardware unique key on the platforms built here. So the key is
  one per device, never shared, written by the step that provisions the device's
  other secrets (row `device-provisioning`), and it never leaves the secure side.
  A device with no key gets no token,
  so its measurements are missing.
- **No dummy provisioning data outside a development build.** TF-M's platforms
  bring a block of dummy provisioning data for development: the hardware unique
  key, the attestation key, the seeds and the public key hashes BL2 trusts. A
  build without `--dev-inputs` leaves all of it out of BL2 and the secure image
  and refuses either image when it still holds any of the secrets or the hashes
  of TF-M's public test keys. TF-M's switch for that data,
  `TFM_DUMMY_PROVISIONING`, does not reach the STM32H573, whose platform compiles
  a filled one-time storage area into BL2: `scripts/tfm-bl2-no-dummy-otp.cmake`
  compiles a blank one in its place, with no file of TF-M changed, and a board
  with that BL2 starts no image until it is provisioned. A signed image names its
  own signing key by hash, in the field `IMAGE_TLV_KEYHASH` and as the signer in
  its boot record; those two places alone are not refused. `make tfm-image-set` refuses such a set too, so
  none is flashed. The device's own values are written when it is provisioned. A
  BL2 built with the public signing key itself (`MCUBOOT_BUILTIN_KEY`), and not
  with its hash, is not refused for that key: it is not provisioning data.
- **The reader is strict.** It takes the `COSE_Sign1` form, the one the build
  uses. It refuses a token that is truncated or not in the
  shape TF-M writes, a component that is missing or named twice, an algorithm
  other than the one the layer's hash-entry names, and a value of another length.
  In version 1 and in the `ATTEST` evidence a refused or absent measurement is
  sent as 32 zero bytes, which matches no reference; version 3 mints no
  certificate.
- **The reference** is the hash in the signed image, which the build recomputes
  before it writes it to the reference CoSWID.

`src/tz/tfm/dice_boot_record.c` is the reader. A development build signs the
non-secure image's hash from it as the firmware measurement, and under version 3
the secure image's beside it; the other inputs of
`src/tz/tfm/dice_inputs_dev.c` are fixed test values. What the read rests on:

- in `scripts/tfm-build.sh`: `TFM_PARTITION_INITIAL_ATTESTATION=ON`, the
  manifest list that `scripts/tfm-attest-manifest.py` writes, and BL2's boot
  records left on
  (`CONFIG_TFM_BOOT_STORE_ENCODED_MEASUREMENTS`, on by default);
- in `src/tz/tfm/tfw_dice.yaml`: `TFM_ATTESTATION_SERVICE` in `dependencies`;
- an Initial Attestation Key, by the rule above: TF-M's dummy key in a
  development build, and in any other the one the device is provisioned with;
- in `test/tfm/ns_dice_smoke/`: an image cannot hold its own measurement, so the
  smoke image prints the evidence and the host compares it with the signed
  image's hash (`scripts/tfm-smoke-attest-check.py`). `make tfm-image-expected
  TFM_SIGNED=<signed image>` derives what depends on that hash, the digest of
  the ATTEST_CSR request among it.

Two runs on QEMU `mps2-an521`, both in CI's `tfm-secure` job, show it on a real
TF-M build:

- `scripts/tfm-qemu-smoke.sh`: a non-secure call to the service is refused.
- `make integration-test-tfm-wire`: the evidence carries the signed non-secure
  image's measurement. Its second part, `scripts/tfm-wire-layers.sh`, builds both
  images for version 3 and boots them twice, before and after one byte of the
  secure image changes (`test/tfm/change_secure_byte.py`) and it is signed again.
  The certificate names `"fw"` and `"s"`, each the signed image's hash, so the
  change moves `"s"` and not `"fw"`.

### The two images under TF-M as a pair

The secure and the non-secure image are updated apart, so a device can come to
run a pair that was never tested together. Three rules bound that:

- **Each image names the oldest partner it works with.** A release signs each
  image with its own version and with the lowest version of the other image it
  was released and tested with. MCUboot carries the second as a dependency
  (`IMAGE_TLV_DEPENDENCY`, a protected TLV), in both directions:

  | In | Names | TF-M's setting, 0.0.0+0 by default |
  |---|---|---|
  | the non-secure image | the least secure version | `MCUBOOT_S_IMAGE_MIN_VER`, which `scripts/tfm-ns-sign.sh` passes to the signing tool |
  | the secure image | the least non-secure version | `MCUBOOT_NS_IMAGE_MIN_VER`, in `bl2/ext/mcuboot/CMakeLists.txt` |

  A minimum of 0.0.0+0 names no partner, so a build without `--dev-inputs`
  refuses it, and refuses to sign an image with no version of its own.
- **BL2 installs no update that breaks the pair.** It compares the versions both
  images would have after the update. When one is below the other's minimum it
  installs neither image, and the device keeps the pair it runs.
- **The limit.** BL2 makes this check when an update waits
  (`context_boot_go` in MCUboot's `boot/bootutil/src/loader.c`), not at each
  start. A pair written straight to the two slots by a debug probe is not
  checked. The release rule covers it: when an image is released that needs a
  newer partner, the references of the partners below that version are withdrawn,
  and go-xkms refuses a layer whose reference is withdrawn.

### Version 3 on ESP-IDF

`make esp32-build` takes `ALIAS_UCCS_V3=1` on the `hmac-p256` tier, the one
ESP32 tier that links the alias certificate builder. The layers are `"fw"` and,
with an application, `"app"`.

- **The reference** is `trusted-firmware.coswid` in the image's build directory.
  Its `"fw"` is the SHA-256 at the end of the sealed image, the one layer 0
  measures and hands over (`boot/hal/esp32/l0_seal.py`), and not a HEX's
  measurement: sealing grows a segment, so the image ESP-IDF writes has another
  digest. `scripts/ref_coswid.py --sealed-image` refuses an image that is not
  sealed, one whose digest does not match its bytes, and one of another build.
  `make coswid-ref` measures a HEX and refuses these boards.
- **The tag-id** is drawn over ESP-IDF's own inputs, because the make build's
  flags do not describe them. After `idf.py reconfigure` and before anything
  compiles, `scripts/ref_coswid.py --esp-idf-build` digests the sdkconfig, the
  compile commands, the link's flags, the sources and headers they name,
  ESP-IDF's components and the toolchain. Each path is named by the root it is
  under, never by where that root lies, so two checkouts of one tree draw one
  tag-id. An input under no known root stops the build.
- **The check on a device** is `wirecheck -reference`: it asks `ATTEST_CERT`
  for a certificate over a fresh nonce and requires the claims set to name the
  image's layers with the reference's tag-id, version and digests.
  `make esp32-qemu-test` runs it on the esp32c3 against the example application.

`scripts/test_esp32_port.py` (class `Version3`) holds the build's steps, the
tag-id and the reference without ESP-IDF. The build's variables are in
[the ESP32-P4 design](../esp32-p4/architecture.md#26-version-3-of-the-claims-set).

### The type of the hardware root

The device knows its root: the crypto tier (`TFW_CRYPTO_NONE`,
`TFW_CRYPTO_SOFTWARE`, `TFW_CRYPTO_SECURE_ELEMENT`, `TFW_CRYPTO_TPM2`,
`TFW_CRYPTO_TRUSTZONE`, `TFW_CRYPTO_SOC_ENCLAVE`, `include/tfw/types.h`),
which CAPS reports. The alias certificate's DiceTcbInfo carries `flags`, where
a software root sets notSecure, and `vendorInfo`, naming the root type
(`soft_root` in `src/caps/alias.c`). Versions 1 and 2 of the claims set carry
no root type. Version 3 carries oemid and hwmodel; hwmodel holds the board number and
the crypto tier, and the tier a verifier reports comes from the CoRIM
endorsement, which is go-xkms's.

### The host decoders

`sdk/go` reads the claims set without verifying it (go-xkms verifies):

- `tfw.AliasUCCS` (`sdk/go/appevidence.go`) returns the claims set from the
  alias certificate's tcg-dice-UCCS-evidence extension.
- `tfw.ApplicationEvidence` (`sdk/go/appevidence.go`) returns the 32 bytes
  of the file `"app"` in claim 273. On versions 1 and 2 that is the one file;
  on version 3 it is the `"app"` layer, and a version-3 set without one is an
  `*EvidenceError`. Any other shape is refused.
- `tfw.DeviceLayers` (`sdk/go/devicelayers.go`) decodes a version-3 set into
  a `DeviceLayerSet`: each `Layer` (name and measurement), `OEMID` and
  `HWModel`. It refuses versions 1 and 2.
- `tfw.SecurityEventDigest` (`sdk/go/appevidence.go`) returns the
  `"a6"` submodule digest of a version-2 or version-3 set.

## Requirements

S is the SPEC row, E this document. A test is `file: TestName` or a C unit
test file.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| 1 | S: the claims set carries the firmware's measurement | done | `src/caps/uccs.c`, `src/caps/uccs_v3.c` | `test/unit/test_uccs.c`, `test/unit/test_uccs_v3.c`; `sdk/go/appevidence_test.go: TestApplicationEvidenceWithoutTheClaim` |
| 2 | S: the claims set carries the application's measurement | done | `src/core/app_runner.c`, `src/caps/uccs.c`, `src/caps/uccs_v3.c` | `sdk/go/appevidence_test.go: TestApplicationEvidenceWithTheClaim`, `TestApplicationEvidenceOnVersion3` |
| 3 | S: the firmware and the application are separate layers, each with its own measurement, both present when an application runs | done under `ALIAS_UCCS_V3=1` | `src/caps/uccs_v3.c`, `src/caps/alias_tmpl_v3.c` | `test/unit/test_uccs_v3.c`, `test/unit/test_csr_v3.c`; `sdk/go/appevidence_test.go: TestDeviceLayersReadsTheVersion3Vectors`, `TestDeviceLayersReadsTheVersion3Certificates` |
| 4 | S: the boot stage is a measured layer in the claims set where something that ran before it took its hash; elsewhere the set leaves it out | done: no platform hands such a hash over ("The boot stage, per platform"), so every set leaves it out | `src/caps/uccs_v3.c`, `scripts/board-check.py` | `test/unit/test_uccs_v3.c: test_no_layer_set_names_boot_without_a_hand_over`; `scripts/test_board_check.py: TestBootLayer` |
| 5 | S: on a board under TF-M the secure side is a measured layer, `"s"`; the i.MX 95 M7 and an OP-TEE TA are reported by the platform that starts them | done for `"s"` under `ALIAS_UCCS_V3=1`; `"m7"` and `"ta"` are names the decoder keeps, and no image of this project emits them | `src/tz/dice_core.c`, `src/tz/tfm/dice_boot_record.c`, `src/caps/uccs_v3.c`, `sdk/go/devicelayers.go` | `test/unit/test_dice_service.c: test_the_secure_side_is_a_layer_of_its_own`; `sdk/go/appevidence_test.go: TestDeviceLayersReadsTheSecureSide`, `TestVersion3EveryLayerName`; `make integration-test-tfm-wire` |
| 6 | S: the claims set names the type of the device's hardware root | version 3: oemid and hwmodel, which holds the board number and the crypto tier; the tier a verifier reports comes from the CoRIM endorsement | `src/caps/uccs_v3.c`, `src/caps/alias.c` (`tfw_alias_hwmodel`) | `test/unit/test_uccs_v3.c`, `test/unit/test_csr_v3.c` |
| 7 | E: every claims-set length stays a constant pinned by a vector, versions 1 and 2 at or under 255 | done | `src/caps/uccs.h`, `src/caps/uccs_v2.h`, `src/caps/uccs_v3.h` | `test/unit/test_uccs.c`, `test/unit/test_uccs_v2.c`, `test/unit/test_uccs_v3.c` |
| 8 | E: `sdk/go` decodes each layer and the root, and `ApplicationEvidence` still answers on every version | done | `sdk/go/appevidence.go`, `sdk/go/devicelayers.go` | `sdk/go/appevidence_test.go: TestDeviceLayersRefusesVersions1And2`, `TestApplicationEvidenceOnVersion3` |
| 9 | E: the SDK's decoders survive every mutation of the new vector | done | — | `sdk/go/cbor_mutate_test.go: TestDeviceLayersMutations` |
| 10 | E: a layer's digest is the hash of the image itself, in the algorithm its hash-entry names; a register's value or any other value derived from the hash is never written as a digest | done | `src/caps/uccs_v3.c`; under TF-M `src/tz/tfm/dice_boot_record.c` | `test/unit/test_dice_boot_record.c`; `make integration-test-tfm-wire` |
| 11 | E: under TF-M the attestation service answers the DICE partition and refuses the non-secure side, and its token never leaves the partition | done | `scripts/tfm-build.sh`, `scripts/tfm-attest-manifest.py`, `src/tz/tfm/dice_boot_record.c` | `scripts/test_tfm_build.py: test_the_attestation_service_is_closed_to_the_non_secure_side`; `scripts/tfm-qemu-smoke.sh` |
| 12 | E: the key of TF-M's attestation token is one per device; a build without `--dev-inputs` never holds any of the platform's dummy provisioning data, the hardware unique key included | the refusal of dummy data is done; the key's provisioning is row `device-provisioning`'s | `scripts/tfm-build.sh`, `scripts/tfm-dummy-data.py` | `scripts/test_tfm_build.py: test_a_release_build_that_holds_dummy_provisioning_data_is_refused`; `scripts/test_tfm_flash_mk.py: test_a_release_set_with_dummy_provisioning_data_is_refused` |
| 13 | E: under TF-M each image has a reference CoSWID of its own; a new non-secure image changes neither the secure image's reference nor the evidence's `tag-id` | done | `scripts/ref_coswid.py`, `scripts/tfm-build.sh`, `mk/arch/cortex-m-targets.mk` | `scripts/test_ref_coswid.py: test_each_image_under_tfm_has_its_own_reference`, `test_a_new_non_secure_image_leaves_the_secure_reference`, `test_a_signed_image_whose_hash_does_not_match_is_refused` |
| 14 | E: under TF-M each image names its own version and the least version of the other it was released and tested with, and BL2 installs no update that breaks the pair | slice 8 of plan 1555 | `scripts/tfm-build.sh`, `scripts/tfm-ns-sign.sh` | `scripts/test_tfm_build.py`, `scripts/test_tfm_ns_sign.py`; `make integration-test-tfm-pair` |

## Test strategy

Host tests pin the bytes, the SDK tests pin the decoding, and a simulator round
must join the two. Requirement numbers are those of "Requirements".
"Blocked" means the case waits for the decision named under "What is left".

| Req. | Tier | Existing test | Missing case | Pass condition |
|---|---|---|---|---|
| 1, 2, 3 | host | `test/unit/test_uccs_v3.c`: `test_v3_fw_is_the_bytes_the_vector_pins`, `test_v3_fw_app_is_the_bytes_the_vector_pins`; `test/unit/test_csr_v3.c`: `test_the_mint_fills_the_layers_and_the_root` | none | the claims set equals the vector byte for byte |
| 1, 2, 3, 8 | simavr | `sdk/go/cmd/tfwctl/device_layers_simavr_test.go`: `TestSimavrVersion3NamesFirmwareAndApplication`, `TestSimavrVersion3FirmwareLayerIsTheReferenceTags` | none | exactly `fw` then `app`; `fw` equals the digest in the image's reference CoSWID and `app` the application's reported evidence |
| 3 | host, simavr | `test/unit/test_csr_v3.c`: `test_an_application_with_no_evidence_is_a_zero_layer`; `sdk/go/cmd/tfwctl/device_layers_simavr_test.go`: `TestSimavrVersion3ApplicationWithoutEvidenceIsAZeroLayer`, on `test/app/no-evidence` | none | `app` is present and all zero; `fw` equals the digest in that image's reference CoSWID |
| 4 | host | `test/unit/test_uccs_v3.c`: `test_no_layer_set_names_boot_without_a_hand_over`; `scripts/test_board_check.py`: `TestBootLayer` | none until a port hands the hash over; then a vector for its layer set, and a simulator round that reads it | no layer set and no board profile names `boot` while the hand-off block has no field for its hash; on a port that has one, `boot` equals the digest the host computes over the boot stage |
| 5 | host | `test/unit/test_uccs_v3.c`: `test_v3_fw_s_is_the_bytes_the_vector_pins`, `test_v3_fw_app_s_is_the_bytes_the_vector_pins`; `test/unit/test_dice_service.c`: `test_the_secure_side_is_a_layer_of_its_own`, `test_the_certificate_is_the_pinned_vector`; `sdk/go/appevidence_test.go`: `TestDeviceLayersReadsTheSecureSide`, `TestVersion3EveryLayerName` | none | the bytes equal the vector and the length is that set's constant; the decoder reads `fw`, `app` and `s` apart |
| 5, 10 | host | `test/unit/test_dice_service.c`: `test_the_partition_takes_both_hashes_from_the_boot_record`, `test_no_secure_hash_mints_no_certificate_with_the_layer`, `test_a_refused_boot_record_mints_no_certificate_with_the_layer` | none | each layer is its own component's hash; without one there is no certificate |
| 5, 10 | QEMU `mps2-an521` | `make integration-test-tfm-wire`: `sdk/go/cmd/tfwctl/device_layers_qemu_test.go`: `TestQEMUTFMVersion3NamesBothImages`; `scripts/test_tfm_wire_layers.py` holds the round's steps on the host | none | `fw` and `s` equal the signed images' hashes; changing one byte of the secure image changes `s` and not `fw` |
| 13 | host | `scripts/test_ref_coswid.py`; `scripts/test_tfm_build.py`: `test_version_three_gives_the_secure_image_its_layer_and_reference`; `scripts/test_alias_v3_build.py`: `test_the_non_secure_image_gets_an_id_header_and_mints_nothing` | none | each image has one reference with its own `tag-id`; a new non-secure image leaves the secure image's as it is |
| 6 | host | `test/unit/test_uccs_v3.c`: `test_v3_oemid_is_pen_29377_and_hwmodel_the_callers` | none | oemid is 29377 and hwmodel is the caller's |
| 7 | host | `test/unit/test_uccs_v3.c`: `test_v3_length_heads_follow_the_layer_set`, `test_v1_is_unchanged`, `test_v2_is_unchanged` | none until a layer set is added | each length equals its constant; versions 1 and 2 do not change |
| 8 | host | `sdk/go/appevidence_test.go`: `TestDeviceLayersReadsTheVersion3Vectors`, `TestDeviceLayersRefusesVersions1And2`, `TestApplicationEvidenceOnVersion3` | none | each layer decodes; versions 1 and 2 are refused by `DeviceLayers` |
| 9 | host | `sdk/go/cbor_mutate_test.go`: `TestDeviceLayersMutations`, seeded with each layer set's vector | none until a layer set is added | no panic on any mutation |
| Refused builds | host | `scripts/test_alias_v3_build.py`: `test_images_that_cannot_carry_v3_are_refused` | none until a refusal is lifted; then that image's own build test, and its simulator round | a refused build fails before it compiles |
| 1, 2, 3, with the event record | host build | `scripts/test_alias_v3_build.py`: `test_the_mps2_image_with_the_event_record_links_version_3`, which builds and links the image and does not run it | none | the image links the version-3 template and carries its tag-id |
| 1, 3, 8, with the event record | QEMU | `make cortex-m-qemu-v3-wire BOARD=mps2-an505`: `sdk/go/cmd/tfwctl/device_layers_qemu_test.go`: `TestQEMUVersion3NamesTheRunningFirmware`; `TestFirmwareAliasCarriesTheRecordDigest` | none | exactly one layer, `fw`, equal to the measurement in the device's own `ATTEST` evidence; the certificate's `"a6"` digest equals the digest of the record `HSM_RECORD_READ` answers, before and after a reported signal |

The host tier runs in `make host-test`, `make sdk-test` and
`make scripts-test`; the simavr rounds run in `make integration-test-boot-4`,
part of `make integration-test-boot`. No bench run is needed for requirements 1 to 3: the
simulator round runs the same mint. The QEMU rounds run in
`make integration-test-cortex-m-wire` and, under TF-M, in
`make integration-test-tfm-wire`. A bench run is needed for a layer only the
silicon can measure.

## What is left

- **eat_profile.** Version 3 writes none, so go-xkms does not appraise its
  layers yet. go-xkms publishes the profile (section 1 names its identifier,
  the OID `1.3.6.1.4.1.29377.102.2`, and section 5 requires the claim), but at
  v0.70.123-alpha it refuses the `software-version` (13) that version 3's CoSWID
  carries. RFC 9393 section 2.4 requires the item, so it stays and the
  profile's revision 2 takes it (go-xkms#2933). The rest of the set verifies
  there. This is slice 3 of [plan 1555](../plans/1555.md).
- **The pair's least versions** (requirement 14), slice 8 ("The two images under
  TF-M as a pair").

Two things are not left. The i.MX 95's M7 (`"m7"`) and the OP-TEE TA (`"ta"`) are
reported by the platform that starts them, and the M7's own image is its `"fw"`
layer. `TZ=1` stays refused: that image links no alias certificate builder, so it
has no claims set.

Slice 3 waits for the go-xkms release that takes `software-version`.
The SPEC row becomes `shipped` only when requirements 1 to 6 all read done, in
the pull request of whichever slice lands last. A decision that a layer is not
in the row changes the SPEC row and the requirement first.
