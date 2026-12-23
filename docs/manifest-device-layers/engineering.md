# Per-layer device evidence — Engineering

> **Status: DRAFT** · Scope: trusted-firmware · Feature: `manifest-device-layers` · Issue #1555 (architect E12-1) · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

SPEC row `manifest-device-layers` (status `planned`): the device's evidence,
the UCCS claims set the alias mint already emits, names each measured layer
of the device (the boot stage, the firmware, the application, and any further
layer the board has) with its measurement, and the type of the device's
hardware root, so a Verifier appraises each layer on its own. go-xkms's
`hardware-root-endorsement` row waits on it; go-xkms owns the appraisal, this
project owns the claims.

This page maps the row to the code and names what finishes it. The wire layout
is decided in the [ADR](adr-claims-layout.md) (owner ruling 2040). Slices 1 to
4 are on main: an image built with `ALIAS_UCCS_V3=1` mints the version-3
claims set, with `"fw"` and `"app"` as layers of their own and the root as
oemid and hwmodel. Slice 5, the boot stage, waits on the owner (question 5),
and so does slice 6, the further layers (question 6).

## What versions 1 and 2 carry

This section describes the default image (`ALIAS_UCCS_V3=0`), the state the
row started from. Paths are from the repository root; line numbers are at the
commit that added this page (#1559).

### The claims set

Two versions, both built by the alias mint at `ATTEST_CERT`:

- Version 1, `TFW_UCCS_LEN` 151 bytes (`src/caps/uccs.h:19`), built by
  `tfw_uccs_encode` (`src/caps/uccs.c:250`), called from the version-1
  certificate template (`src/caps/alias_tmpl_v1.c:245`). Claims: nonce (10),
  ueid (256), measurements (273, `src/caps/uccs.c:76`). Pinned byte for byte
  by `TFWV_UCCS` (`testdata/uccs_vectors.h:113`) in `test/unit/test_uccs.c`.
- Version 2 (#283), `TFW_UCCS_V2_LEN` 252 bytes, `TFW_UCCS_VERSION` 2
  (`src/caps/uccs_v2.h:25-26`), built by `tfw_uccs_encode_v2`
  (`src/caps/uccs_v2.c:50`), called from the version-2 template
  (`src/caps/alias_tmpl_v2.c:241`) on `TFW_FEATURE_HSM` images only. Version
  1's claims plus eat_profile (265) and submods (266,
  `src/caps/uccs_v2.c:19-20`), whose one entry `"a6"` is the Detached
  Submodule Digest of the security-event record. Pinned by `TFWV_UCCS_V2`
  (`testdata/uccs_vectors.h:387`) in `test/unit/test_uccs_v2.c`.

Both lengths are constants, not bounds: the certificate template bakes the
DER lengths around the extension into flash (`src/caps/uccs.h:10-17`), and the
version-2 length must stay at or under 255 (`src/caps/uccs_v2.h:20-22`). A
per-layer claim moves both and needs new vectors.

### Layer by layer

| Layer | In the evidence today | Where |
|---|---|---|
| Boot stage (tfw-boot, ESP32 layer 0, the vendor ROM/secure boot) | absent: no claim names it and no measurement of it is carried | — |
| Firmware | one 32-byte SHA-256 in claim 273, but only when no application supplies evidence; the same 32 bytes are the alias mint's `measurement` (`src/caps/alias.c:255`, `src/caps/alias.c:315`) | `tfw_uccs_measurements` (`src/caps/uccs.c:240`) |
| Application | when an application runs and answers `tfw_app_evidence` (`src/core/app_runner.c:126`), its 32 bytes replace the firmware hash in the same slot of claim 273 | `src/caps/attest.h:38` |
| Further layers (TrustZone secure side, M7 on i.MX 95, OP-TEE TA) | absent | — |
| Security-event record (A6) | version 2 only: submods `"a6"` | `src/caps/uccs_v2.c:50` |

Claim 273 holds exactly one `[258, CoSWID]` entry. The CoSWID
(`coswid`, `src/caps/uccs.c:191`, `TFW_UCCS_COSWID_LEN` 84 at
`src/caps/uccs.h:25`) has one evidence file, fs-name `"app"`
(`src/caps/uccs.c:133`), with one sha-256 hash-entry. So the firmware and the
application share one slot under one name, and a Verifier cannot tell from the
claims set which of the two the 32 bytes are.

### The type of the hardware root

The device knows its root: the crypto tier, `TFW_CRYPTO_NONE`,
`TFW_CRYPTO_SOFTWARE`, `TFW_CRYPTO_SECURE_ELEMENT`, `TFW_CRYPTO_TPM2`,
`TFW_CRYPTO_TRUSTZONE`, `TFW_CRYPTO_SOC_ENCLAVE`
(`include/tfw/types.h:56-65`), which CAPS reports. The evidence carries only
one bit of it: the alias certificate's DiceTcbInfo extension carries flags
only (`src/caps/alias_tmpl_v1.c:80`), and a software root sets notSecure
(`soft_root`, `src/caps/alias.c:152`). The UCCS claims set carries no root
type.

### The host decoders

`sdk/go` reads the claims set without verifying it (go-xkms verifies):

- `tfw.AliasUCCS` (`sdk/go/appevidence.go:41`) returns the claims set from
  the alias certificate's tcg-dice-UCCS-evidence extension.
- `tfw.ApplicationEvidence` (`sdk/go/appevidence.go:75`) returns the 32 bytes
  of the one file `"app"` in claim 273, from either version, and refuses any
  other shape, including a second measurement entry ("measurements claim is
  not exactly one entry").
- `tfw.SecurityEventDigest` (`sdk/go/appevidence.go:145`) returns the
  version-2 `"a6"` submodule digest.

A version-3 set is read by `tfw.DeviceLayers` (`sdk/go/devicelayers.go`,
slice 4), and `ApplicationEvidence` answers its `"app"` layer.

## Requirements

S is the SPEC row, E this document. A test is `file: TestName` or a C unit
test file.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| 1 | S: the claims set carries the firmware's measurement | done | `src/caps/uccs.c` (`tfw_uccs_measurements`) | `test/unit/test_uccs.c`; `sdk/go/appevidence_test.go: TestApplicationEvidenceWithoutTheClaim` |
| 2 | S: the claims set carries the application's measurement | done (shares the firmware's slot) | `src/core/app_runner.c`, `src/caps/uccs.c` | `sdk/go/appevidence_test.go: TestApplicationEvidenceWithTheClaim` |
| 3 | S: the firmware and the application are separate layers, each with its own measurement, both present when an application runs | done with `ALIAS_UCCS_V3=1` | `src/caps/uccs_v3.c`, `src/caps/alias_tmpl_v3.c` | `test/unit/test_uccs_v3.c`, `test/unit/test_csr_v3.c` |
| 4 | S: the boot stage is a measured layer in the claims set | blocked on the owner (question 5): no boot hand-off carries a measurement of the stage | — | — |
| 5 | S: any further layer the board has (secure side, co-processor, TA) is a measured layer | names fixed and decoded (`"s"`, `"m7"`, `"ta"`); no image emits one (question 6) | `sdk/go/devicelayers.go` | `sdk/go/appevidence_test.go: TestVersion3EveryLayerName` |
| 6 | S: the claims set names the type of the device's hardware root | done with `ALIAS_UCCS_V3=1` (oemid and hwmodel; the tier is a CoRIM endorsement) | `src/caps/alias.c` (`tfw_alias_hwmodel`), `src/caps/uccs_v3.c` | `test/unit/test_uccs_v3.c`, `test/unit/test_csr_v3.c` |
| 7 | E: every claims-set length stays a constant pinned by a vector, version 2's at or under 255 | done for v1/v2 | `src/caps/uccs.h`, `src/caps/uccs_v2.h` | `test/unit/test_uccs.c`, `test/unit/test_uccs_v2.c` |
| 8 | E: `sdk/go` decodes each layer and the root type, and `ApplicationEvidence` still answers on every version | done | `sdk/go/devicelayers.go`, `sdk/go/appevidence.go` | `sdk/go/appevidence_test.go: TestDeviceLayersReadsTheVersion3Vectors`, `TestApplicationEvidenceOnVersion3` |
| 9 | E: the SDK's decoders survive every mutation of the new vector | done | `sdk/go/devicelayers.go` | `sdk/go/cbor_mutate_test.go: TestDeviceLayersMutations` |

## Open questions for the owner

The owner answered these in owner ruling 2040 (2026-12-17) through the ADR
[per-layer evidence on EAT, CoRIM and CoSWID](adr-claims-layout.md)
(ACCEPTED, owner ruling 2040). What is left: the profile identifier, to
go-xkms#2933, and questions 5 and 6 below for the boot stage and the further
layers. The ADR gives an answer to each on standard formats, with its alternatives: the
EAT profile go-xkms#2933 is asked to publish, one evidence file per layer in
the one CoSWID of measurements (273), short fs-names, oemid (the IANA Private
Enterprise Number 29377, a CBOR unsigned integer) and hwmodel with
the tier in a CoRIM endorsement, a fixed layer set per image and a wider
length cap. It replaces question 1 (no new home-made version) and lists
what in the shipped versions 1 and 2 is this project's own format.

1. **Version.** A new claims-set version 3 (new `TFW_UCCS_VERSION`, new
   eat_profile URI, new template and vectors), or an additive change to
   version 2? Version 1 has no eat_profile, so a change to it is a change a
   Verifier cannot tell apart.
2. **Shape of the layers.** One CoSWID per layer in claim 273 (several
   `[258, CoSWID]` entries, each with its own fs-name), one CoSWID with one
   evidence file per layer, or one submodule per layer under submods (266)
   beside `"a6"`?
3. **Layer names and keys.** The fs-name or submodule name of each layer
   (today only `"app"` exists), and whether the boot stage uses a
   standard name.
4. **Root type claim.** Which claim carries the root type (a private-use
   claim key, a value inside an existing claim, or the DiceTcbInfo `type`
   field in the certificate), and its value set: the `TFW_CRYPTO_*` tier
   numbers as they are, or a registry go-xkms defines.
5. **Boot-stage measurement source.** What the firmware may claim about the
   stage that booted it: on AVR tfw-boot verifies the image but hands no
   measurement of itself to the application; on composed platforms the
   vendor's boot chain (MCUboot/TF-M, ESP-IDF, AHAB) owns it. The hand-off
   block (`include/tfw/boot.h`, version 4, written by tfw-boot and by the
   ESP32's layer 0) has one measurement, the application image's, which is
   already the `"fw"` layer: a `"boot"` layer needs a new field and an owner
   decision on who may measure the stage.
6. **Fixed width.** Which tiers and boards carry which layers; every set
   stays a fixed length per image so the template still holds.

## Remaining slices

Slices 2, 3 and 4 are done, without eat_profile, which lands when go-xkms#2933
names the profile identifier; what each built is in
[the plan](../plans/1555.md). Slices 5 and 6 are left, and both wait on the
owner; neither waits on the other.

5. **Boot-stage measurement.** Files: the boot hand-off per platform
   (tfw-boot on AVR, layer 0 on the ESP32), only where question 5 is
   answered. First edit: the hand-off record the application reads. Test: the
   board's boot unit test and the simulator round that reads the claim.

6. **Further layers.** The TrustZone secure side (`"s"`), the i.MX 95's M7
   (`"m7"`) and the OP-TEE TA (`"ta"`) as measured layers on the boards that
   have them, only where question 6 is answered: which board and tier carries
   which layer, and what measures it. One PR per layer. First edit: the
   version-3 layer set in `src/caps/uccs_v3.c`. Test: a vector per new layer
   set in `test/unit/test_uccs_v3.c`, and the board's own test that the
   measurement is the layer's.

The SPEC row flips to `shipped` only when requirements 1 to 6 all read done:
in the PR of whichever slice lands last, never with slice 5 while requirement
5 is open. An owner decision that a layer is not in the row changes the SPEC
row and the requirement here first.
