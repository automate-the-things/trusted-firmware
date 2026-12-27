# Per-layer device evidence — Engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Feature: `manifest-device-layers` · Issue #1555 · Last verified: 2026-12-24
> Conflicts with this document are defects. Fix them here first.

SPEC row `manifest-device-layers` (status `in progress`): the device's evidence,
the UCCS claims set the alias mint emits, names each measured layer of the
device (the boot stage, the firmware, the application, and any further layer
the board has) with its measurement, and the type of the device's hardware
root, so a Verifier appraises each layer on its own. go-xkms's
`hardware-root-endorsement` row waits on it; go-xkms owns the appraisal, this
project owns the claims.

The layout is decided in [the claims-layout ADR](adr-claims-layout.md):
version 3 of the claims set, below. Slices 1 to 4 are on main: an image built
with `ALIAS_UCCS_V3=1` mints version 3, with `"fw"` and `"app"` as layers of
their own and the root as oemid and hwmodel. Slice 5, the boot stage, and
slice 6, the secure side, are left. This
page maps the row to the code and names what is left.

## What the evidence carries

Paths are from the repository root.

### The claims set

Three versions, each built by the alias mint at `ATTEST_CERT`:

- **Version 1**, the default. `TFW_UCCS_LEN` 151 bytes (`src/caps/uccs.h`),
  built by `tfw_uccs_encode` (`src/caps/uccs.c`) for the version-1
  certificate template (`src/caps/alias_tmpl_v1.c`). Claims: nonce (10),
  ueid (256), measurements (273). Pinned byte for byte by `TFWV_UCCS`
  (`testdata/uccs_vectors.h`) in `test/unit/test_uccs.c`.
- **Version 2**, on `HSM=1` images. `TFW_UCCS_V2_LEN` 252 bytes,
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
  always and `"app"` when the image links an application. eat_profile is not
  written yet: the go-xkms EAT profile names its identifier (section 1) and
  requires the claim (section 5), but refuses this set's software-version
  (below). Pinned by `TFWV_UCCS_V3_FW`
  (170 bytes) and `TFWV_UCCS_V3_FW_APP` (215 bytes) in
  `test/unit/test_uccs_v3.c`; the certificate and CSR forms in
  `test/unit/test_alias_v3_forms.c` and `test/unit/test_csr_v3.c`.
  `mk/firmware.mk` refuses `ALIAS_UCCS_V3=1` with `TZ=1`, `TFM_NS=1`, the
  ESP-IDF build, `HSM=1`, and a tier that links no alias certificate builder.

Each length is a constant per image, not a bound: the certificate template
bakes the DER lengths around the extension into flash. Versions 1 and 2 stay
at or under 255 bytes (`src/caps/uccs.h`, `src/caps/uccs_v2.h`); version 3's
length is a `uint16_t` (`TFW_UCCS_V3_LEN` in `src/caps/uccs_v3.h`).

### Layer by layer

| Layer | Versions 1 and 2 | Version 3 |
|---|---|---|
| Boot stage (tfw-boot, ESP32 layer 0, the vendor ROM/secure boot) | absent | absent |
| Firmware | the 32-byte SHA-256 in claim 273's one file `"app"`, only when no application supplies evidence | its own file-entry `"fw"` |
| Application | `tfw_app_evidence` (`src/core/app_runner.c`) replaces the firmware hash in the same file | its own file-entry `"app"` |
| Further layers (TrustZone secure side, M7 on i.MX 95, OP-TEE TA) | absent | absent |
| Security-event record (A6) | version 2 only: submods `"a6"` | refused at build time (`HSM=1`) |

In versions 1 and 2 the firmware and the application share one file under one
name, so a Verifier cannot tell from the claims set which of the two the 32
bytes are. Version 3 names each.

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
  version-2 `"a6"` submodule digest.

## Requirements

S is the SPEC row, E this document. A test is `file: TestName` or a C unit
test file.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| 1 | S: the claims set carries the firmware's measurement | done | `src/caps/uccs.c`, `src/caps/uccs_v3.c` | `test/unit/test_uccs.c`, `test/unit/test_uccs_v3.c`; `sdk/go/appevidence_test.go: TestApplicationEvidenceWithoutTheClaim` |
| 2 | S: the claims set carries the application's measurement | done | `src/core/app_runner.c`, `src/caps/uccs.c`, `src/caps/uccs_v3.c` | `sdk/go/appevidence_test.go: TestApplicationEvidenceWithTheClaim`, `TestApplicationEvidenceOnVersion3` |
| 3 | S: the firmware and the application are separate layers, each with its own measurement, both present when an application runs | done under `ALIAS_UCCS_V3=1` | `src/caps/uccs_v3.c`, `src/caps/alias_tmpl_v3.c` | `test/unit/test_uccs_v3.c`, `test/unit/test_csr_v3.c`; `sdk/go/appevidence_test.go: TestDeviceLayersReadsTheVersion3Vectors`, `TestDeviceLayersReadsTheVersion3Certificates` |
| 4 | S: the boot stage is a measured layer in the claims set where something that ran before it took its hash; elsewhere the set leaves it out | open: no platform hands such a hash over, so no set names it; the rule's test is slice 5 | — | — |
| 5 | S: on a board under TF-M the secure side is a measured layer, `"s"`; the i.MX 95 M7 and an OP-TEE TA are reported by the platform that starts them | names fixed and decoded (`"boot"`, `"s"`, `"m7"`, `"ta"`); no image emits one | `sdk/go/devicelayers.go` | `sdk/go/appevidence_test.go: TestVersion3EveryLayerName` |
| 6 | S: the claims set names the type of the device's hardware root | version 3: oemid and hwmodel, which holds the board number and the crypto tier; the tier a verifier reports comes from the CoRIM endorsement | `src/caps/uccs_v3.c`, `src/caps/alias.c` (`tfw_alias_hwmodel`) | `test/unit/test_uccs_v3.c`, `test/unit/test_csr_v3.c` |
| 7 | E: every claims-set length stays a constant pinned by a vector, versions 1 and 2 at or under 255 | done | `src/caps/uccs.h`, `src/caps/uccs_v2.h`, `src/caps/uccs_v3.h` | `test/unit/test_uccs.c`, `test/unit/test_uccs_v2.c`, `test/unit/test_uccs_v3.c` |
| 8 | E: `sdk/go` decodes each layer and the root, and `ApplicationEvidence` still answers on every version | done | `sdk/go/appevidence.go`, `sdk/go/devicelayers.go` | `sdk/go/appevidence_test.go: TestDeviceLayersRefusesVersions1And2`, `TestApplicationEvidenceOnVersion3` |
| 9 | E: the SDK's decoders survive every mutation of the new vector | done | — | `sdk/go/cbor_mutate_test.go: TestDeviceLayersMutations` |

## Test strategy

Host tests pin the bytes, the SDK tests pin the decoding, and a simulator round
must join the two. Requirement numbers are those of "Requirements".
"Blocked" means the case waits for the decision named under "What is left".

| Req. | Tier | Existing test | Missing case | Pass condition |
|---|---|---|---|---|
| 1, 2, 3 | host | `test/unit/test_uccs_v3.c`: `test_v3_fw_is_the_bytes_the_vector_pins`, `test_v3_fw_app_is_the_bytes_the_vector_pins`; `test/unit/test_csr_v3.c`: `test_the_mint_fills_the_layers_and_the_root` | none | the claims set equals the vector byte for byte |
| 1, 2, 3, 8 | simavr/QEMU | none on version 3; the decoder is held by `sdk/go/appevidence_test.go`: `TestDeviceLayersReadsTheVersion3Certificates` | an image built with `ALIAS_UCCS_V3=1` and an application answers `ATTEST_CERT`, and `tfw.DeviceLayers` reads the certificate | exactly `fw` then `app`; `fw` equals the image's measurement and `app` the application's reported evidence |
| 3 | simavr/QEMU | host only: `test/unit/test_csr_v3.c`: `test_an_application_with_no_evidence_is_a_zero_layer` | the same round with an application that reports no evidence | `app` is present and all zero; `fw` is unchanged |
| 4 | host, then simavr/QEMU | `sdk/go/appevidence_test.go`: `TestVersion3EveryLayerName` (the name only) | blocked: the board's boot unit test writes the stage's measurement to the hand-off, and the simulator round reads it | `boot` equals the digest the host computes over the boot stage; a hand-off without the field is refused, never reported as zero |
| 5 | host | `sdk/go/appevidence_test.go`: `TestVersion3EveryLayerName` | blocked: one vector per new layer set (`s`, `m7`, `ta`) in `test/unit/test_uccs_v3.c` | the bytes equal the vector and the length is that set's constant |
| 5 | QEMU or bench, per board | none | blocked: the board's test that the measurement is the layer's | changing one byte of the layer changes its measurement and no other layer's |
| 6 | host | `test/unit/test_uccs_v3.c`: `test_v3_oemid_is_pen_29377_and_hwmodel_the_callers` | none | oemid is 29377 and hwmodel is the caller's |
| 7 | host | `test/unit/test_uccs_v3.c`: `test_v3_length_heads_follow_the_layer_set`, `test_v1_is_unchanged`, `test_v2_is_unchanged` | none until a layer set is added | each length equals its constant; versions 1 and 2 do not change |
| 8 | host | `sdk/go/appevidence_test.go`: `TestDeviceLayersReadsTheVersion3Vectors`, `TestDeviceLayersRefusesVersions1And2`, `TestApplicationEvidenceOnVersion3` | none | each layer decodes; versions 1 and 2 are refused by `DeviceLayers` |
| 9 | host | `sdk/go/cbor_mutate_test.go`: `TestDeviceLayersMutations` | add each new layer set's vector as a seed | no panic on any mutation |
| Refused builds | host | `scripts/test_alias_v3_build.py`: `test_images_that_cannot_carry_v3_are_refused` | when a refusal is lifted, that image joins the simulator round | a refused build fails before it compiles |

The host tier runs in `make host-test`, `make sdk-test` and
`make scripts-test`. No bench run is needed for requirements 1 to 3: the
simulator round runs the same mint. A bench run is needed for a layer only the
silicon can measure.

## What is left

- **eat_profile.** Version 3 writes none, so go-xkms does not appraise its
  layers yet. go-xkms publishes the profile (section 1 names its identifier,
  the OID `1.3.6.1.4.1.29377.102.2`, and section 5 requires the claim), but at
  v0.70.25-alpha it refuses the `software-version` (13) that version 3's CoSWID
  carries. RFC 9393 section 2.4 requires the item, so it stays and the
  profile's revision 2 takes it (go-xkms#2933). The rest of the set verifies
  there. This is slice 8.
- **Boot-stage measurement** (requirement 4). The boot hand-off per platform
  (tfw-boot on AVR, layer 0 on the ESP32) carries no measurement of the boot
  stage to the application. On composed platforms the vendor's boot chain
  (MCUboot/TF-M, ESP-IDF, AHAB) owns it. The hand-off block
  (`include/tfw/boot.h`, version 4, written by tfw-boot and by the ESP32's
  layer 0) has one measurement, the application image's, which is already the
  `"fw"` layer. A `"boot"` layer is named only where something that ran before
  the stage took its hash and handed it over; a stage never measures itself.
  This is slice 5: the table of platforms on this page, and the test that no
  layer set names `"boot"` without such a hand-over.
- **Further layers** (requirement 5). This is slice 6: the TrustZone secure side
  (`"s"`) on the boards under TF-M, from the boot record MCUboot hands to the
  secure world, each set still a fixed length per image. The i.MX 95's M7
  (`"m7"`) and the OP-TEE TA (`"ta"`) are reported by the platform that starts
  them; the M7's own image is its `"fw"` layer. Its first edit is the version-3
  layer set in `src/caps/uccs_v3.c`; its tests are a vector per new layer set in
  `test/unit/test_uccs_v3.c` and the test on QEMU that the measurement is the
  secure image's.
- **Builds version 3 refuses**: `TZ=1`, `TFM_NS=1`, ESP-IDF and `HSM=1`.

Slice 5 waits for nothing, slice 6 for the boot record (plan 608, question 7) and
slice 8 for the go-xkms release that takes `software-version`; none waits on another.
The SPEC row becomes `shipped` only when requirements 1 to 6 all read done, in
the pull request of whichever slice lands last. A decision that a layer is not
in the row changes the SPEC row and the requirement first.
