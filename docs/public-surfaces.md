# Public surfaces

> **Status: NORMATIVE** · Scope: every public surface of trusted-firmware · Last verified: 2026-12-10
> Each surface another party depends on, where it is defined, what versions it, and the guard that fails the build when it changes incompatibly (row #1547, public-surface-stability).

A public surface is anything a host, a verifier, a device in the field or a
later image reads that this repository writes: the wire protocol, the Go SDK and
`tfwctl`, the image and its manifest, the provisioning record, the persistent
layouts a new image must read, and the attestation evidence.

`scripts/public_surfaces_check.py` reads the table below and fails
(`make scripts-test`, through `scripts/test_public_surfaces.py`) when a version
source it names is missing or holds another value, or when a path it names does
not exist. Change the version in the code and in this table in the same commit.

## Compatibility policy

- **Before the version 1 release-candidate freeze:** any surface may change, with
  no compatibility or migration code.
- **From the v1 RC freeze:** no removal and no incompatible change within a
  major version; additive change only; a deprecation period stated in the
  release notes; an upgrade from the previous release tested in CI. A device in
  the field is never required to take two updates to stay compatible.

Every row below is under this policy; the table says only where it stands today.

## The surfaces

A version source is written `` `path:SYMBOL = value` `` (a C `#define` or a Go
constant), or `` `path = value` `` for a file whose whole content is the
version. "none" means the surface has no version of its own today.

| Surface | Defined in | Version source = current value | Guard today |
|---|---|---|---|
| Wire protocol: frame format | `include/tfw/protocol.h`, `sdk/go/codec.go` | `include/tfw/protocol.h:TFW_PROTO_VERSION_MAJOR = 2`, `include/tfw/protocol.h:TFW_PROTO_VERSION_MINOR = 0`, `sdk/go/codec.go:ProtoVersionMajor = 2`, `sdk/go/codec.go:ProtoVersionMinor = 0` | `make verify-vectors`, `sdk/go/protocol_constants_test.go` |
| Wire protocol: command ids | `src/core/commands.def`, `include/tfw/protocol.h`, `sdk/go/commands.go` | the protocol version above: `include/tfw/protocol.h:TFW_PROTO_VERSION_MAJOR = 2` | `make verify-vectors`, `sdk/go/protocol_constants_test.go` |
| Wire protocol: status codes | `include/tfw/status.h`, `sdk/go/errors.go` | the protocol version above: `include/tfw/protocol.h:TFW_PROTO_VERSION_MAJOR = 2` | none yet (no test mirrors `include/tfw/status.h` in the SDK) |
| Go SDK exported API | `sdk/go` | the release version: `VERSION = 0.4.0-alpha` (the module path has no `/vN` suffix) | `make api-doc-check` |
| `tfwctl` verbs, flags and output | `sdk/go/cmd/tfwctl`, `docs/host-sdk/cli.md` | the release version: `VERSION = 0.4.0-alpha` | `scripts/cli-doc-check.py` (verbs and flags only; output none yet) |
| Image trailer | `include/tfw/boot.h`, `sdk/go/image.go` | `include/tfw/boot.h:TFW_BOOT_TRAILER_VERSION = 1`, `sdk/go/image.go:ImageTrailerVersion = 1` | `sdk/go/image_constants_test.go`, `sdk/go/image_vectors_test.go`, `sdk/go/trailer_vectors_test.go` |
| Signed manifest subset an image carries (SUIT) | `src/core/suit_cbor.h`, `src/core/suit_integrated.c` | `src/core/suit_cbor.h:TFW_SUIT_MAN_VERSION = 1` (the suit-manifest-version key; its value, 1, is a literal in `src/core/suit_integrated.c`) | none yet |
| Provisioning record | `sdk/go/cmd/tfwprov/record.go` | none (a JSON object `{ueid, cnf}` with no version field) | none yet |
| Persistent layout: EEPROM platform block | `include/tfw/boot.h`, `sdk/go/platform.go` | `include/tfw/boot.h:TFW_BOOT_EE_VERSION = 2`, `sdk/go/platform.go:platformVersion = 2` | `sdk/go/platform_constants_test.go` |
| Persistent layout: EEPROM network configuration | `include/tfw/eth.h`, `sdk/go/netcfg.go` | `include/tfw/eth.h:TFW_NETCFG_VERSION = 1`, `sdk/go/netcfg.go:netcfgVersion = 1` | `sdk/go/header_mirrors_test.go` |
| Persistent layout: EEPROM boot records (confirm, update request, auth) | `include/tfw/boot.h` | none (each record has a magic, no version) | none yet |
| Persistent layout: the external store | `src/core/ota_store.h`, `src/core/ota_stage.h` | none (the staged image carries its own trailer version) | none yet |
| Attestation evidence: ATTEST response | `include/tfw/protocol.h` | `include/tfw/protocol.h:TFW_ATTEST_VERSION = 1` | none yet |
| Attestation evidence: alias certificate | `src/caps/alias.c`, `src/caps/alias_tmpl.h` | none (the claims-set version is chosen at link time: `src/caps/alias_tmpl_v1.c` or `src/caps/alias_tmpl_v2.c`) | `sdk/go/appevidence_test.go` |
| Attestation evidence: UCCS claims | `src/caps/uccs_v2.h`, `sdk/go/appevidence.go` | `src/caps/uccs_v2.h:TFW_UCCS_VERSION = 2` | `sdk/go/appevidence_test.go` |
| Attestation evidence: DICE PSA token (TF-M) | `include/tfw/dice_psa.h` | `include/tfw/dice_psa.h:TFW_DICE_PSA_VERSION = 1` | none yet |

## Next slices

The guards row #1547 names that do not exist yet, one per line:

- **Recorded device frames replayed**: frames recorded from each released
  image, replayed against the current SDK and `tfwsim`; a Go test under
  `sdk/go` with the recordings in `testdata/`.
- **Golden images and trailers from earlier releases**: each release's signed
  image and trailer kept in `testdata/`, verified by the current boot code in
  the boot test harness (`make boot-test`).
- **Update from the previous release's image**: `tfwsim` boots the previous
  release's image, takes an OTA update to the current one, and reads its EEPROM
  and external store; an integration target beside the OTA tests.
- **SUIT manifest subset**: golden manifests from earlier releases parsed by the
  current `src/core/suit_integrated.c` in the host tests.
- **Provisioning record**: a version field in the `tfwprov` record, and
  recorded records read by the current `tfwprov`.
- **`tfwctl` output**: golden output of each verb compared under the
  `sdk/go/cmd/tfwctl` tests.
- **External store and EEPROM boot records**: a layout version, and golden
  dumps from earlier releases read by the current image in `tfwsim`.
- **Status codes**: a test under `sdk/go` that reads `include/tfw/status.h`
  and asserts each code the SDK maps, beside `sdk/go/header_mirrors_test.go`.
- **ATTEST response**: golden ATTEST responses from earlier releases parsed by
  the current SDK, a Go test under `sdk/go` with the recordings in `testdata/`.
- **DICE PSA token**: a golden token from each release checked by the xkms
  adapter tests (`make xkms-test`).
