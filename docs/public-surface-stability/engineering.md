# Public surfaces

> **Status: NORMATIVE** · Scope: every public surface of trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.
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

- **Until the production release of the platform's version 1:** any surface may
  change, in a release candidate too, with no compatibility or migration code.
- **From that release:** no removal and no incompatible change within a
  major version; additive change only; a deprecation period stated in the
  release notes; an upgrade from the previous release tested in CI. A device in
  the field is never required to take two updates to stay compatible.
- **A security fix** may break a surface from that release on only when no
  compatible fix exists. The project owner approves each case, and the release
  notes name the break, the reason and what to use instead. An approved break
  must be recorded where the guards read it, with the surface, the exact change,
  the release, the reason, the replacement and the reference of the approval: a
  guard accepts exactly that change, and rewriting a golden is no way to accept
  a break. A record of a break not yet released fails the build when it matches
  no change; the commit that prepares the release moves it to the released part
  of the list, where it stays for the rest of the major version. The list is
  planned (#2006, [plan](../plans/2006.md)).
- **A draft standard** a surface follows may change: the new form is then added
  beside the old one, and both are written and tested until the old one may go.

Every row below is under this policy; the table says only where it stands today.

## The surfaces

A version source is written `` `path:SYMBOL = value` `` (a C `#define` or a Go
constant), or `` `path = value` `` for a file whose whole content is the
version. "none" means the surface has no version of its own today.

| Surface | Defined in | Version source = current value | Guard today |
|---|---|---|---|
| Wire protocol: frame format | `include/tfw/protocol.h`, `sdk/go/codec.go` | `include/tfw/protocol.h:TFW_PROTO_VERSION_MAJOR = 2`, `include/tfw/protocol.h:TFW_PROTO_VERSION_MINOR = 0`, `sdk/go/codec.go:ProtoVersionMajor = 2`, `sdk/go/codec.go:ProtoVersionMinor = 0` | `make verify-vectors`, `sdk/go/protocol_constants_test.go`, `sdk/go/frames_golden_test.go` (frames recorded from `tfwsim` in `sdk/go/testdata/frames/`, named with the release whose image answered, or `tree` for the calls that release lacks, decoded by the current SDK), `sdk/go/frames_replay_tfwsim_test.go` under `make sdk-test` (each recorded request sent to the current `tfwsim`, which must give the recorded response; the v0.4.2-alpha recording drives pins the store holds, so it must give every recorded response on `tfwsim-otaboot`, which has no store, and on `tfwsim` differ in exactly the calls the test lists) |
| Wire protocol: command ids | `src/core/commands.def`, `include/tfw/protocol.h`, `sdk/go/commands.go` | the protocol version above: `include/tfw/protocol.h:TFW_PROTO_VERSION_MAJOR = 2` | `make verify-vectors`, `sdk/go/protocol_constants_test.go` |
| Wire protocol: status codes | `include/tfw/status.h`, `sdk/go/errors.go` | the protocol version above: `include/tfw/protocol.h:TFW_PROTO_VERSION_MAJOR = 2` | `sdk/go/status_mirror_test.go`, `scripts/test_status_mirror.py` |
| Go SDK exported API | `sdk/go` | none in the tree: the release is the newest `sdk/go/v*` tag (the module path has no `/vN` suffix) | `sdk/go/api_surface_test.go` (each public package, keyed by its path in the module: functions and methods with their signatures, struct fields in their order, interface methods, constants with their types and values (an unexported one a public type uses included), variables with their types, and the build constraint of a symbol not in every build, recorded in `sdk/go/testdata/api/`; `-update-api` rewrites them), `make api-doc-check` (every exported name has a row in `docs/host-sdk/api.md`, and runs that test) |
| xkms adapter exported API | `xkms` | none in the tree: the release is the newest `xkms/v*` tag (the module path has no `/vN` suffix) | `xkms/api_surface_test.go` under `make xkms-test` (each public package, `xkms` and `xkms/avr`: functions and methods with their signatures, struct fields in their order with their tags, constants with their types and values, variables with their types, and what each alias stands for, recorded in `xkms/testdata/api/`; `-update-api` rewrites them), `make api-doc-check` (every exported name has a row in `docs/xkms-adapter/api.md`) |
| `tfwctl` verbs, flags and output | `sdk/go/cmd/tfwctl`, `docs/host-sdk/cli.md` | none in the tree: the release is the newest `sdk/go/v*` tag | `scripts/cli-doc-check.py` (verbs and flags), `sdk/go/cmd/tfwctl/golden_test.go` (usage text and each verb's output, goldens in `sdk/go/cmd/tfwctl/testdata/`) |
| Image trailer | `include/tfw/boot.h`, `sdk/go/image.go` | `include/tfw/boot.h:TFW_BOOT_TRAILER_VERSION = 1`, `sdk/go/image.go:ImageTrailerVersion = 1` | `sdk/go/image_constants_test.go`, `sdk/go/image_vectors_test.go`, `sdk/go/trailer_vectors_test.go`, `test/unit/boot/test_boot_policy.c` under `make boot-test` (signed images with their trailers in `test/data/boot-images/`, named with the release that wrote them, verified by the current tfw-boot), `make integration-test-boot-upgrade` (below) |
| Signed manifest subset an image carries (SUIT) | `src/core/suit_cbor.h`, `src/core/suit_integrated.c` | `src/core/suit_cbor.h:TFW_SUIT_MAN_VERSION = 1` (the suit-manifest-version key; its value, 1, is a literal in `src/core/suit_integrated.c`) | `test/unit/test_suit_golden.c` (golden envelopes in `test/data/suit/`, named with the release they were recorded at) |
| Provisioning record | `sdk/go/cmd/tfwprov/record.go` | `sdk/go/cmd/tfwprov/record.go:recordVersion = 1` (the record's `version` member; a record without it is version 1, and version 1 is written without it, so released records and readers are unchanged) | `sdk/go/cmd/tfwprov/record_golden_test.go` (records written by `tfwprov` in `sdk/go/cmd/tfwprov/testdata/records/`, named with the release that wrote them, read and rewritten byte for byte by the current `tfwprov`) |
| Persistent layout: EEPROM platform block | `include/tfw/boot.h`, `sdk/go/platform.go` | `include/tfw/boot.h:TFW_BOOT_EE_VERSION = 2`, `sdk/go/platform.go:platformVersion = 2` | `sdk/go/platform_constants_test.go`; the block v0.5.2-alpha wrote, `test/data/eeprom/`, read by `make boot-test` (`test_boot_platform`) and rewritten byte for byte by `sdk/go/eeprom_golden_test.go` |
| Persistent layout: EEPROM network configuration | `include/tfw/eth.h`, `sdk/go/netcfg.go` | `include/tfw/eth.h:TFW_NETCFG_VERSION = 1`, `sdk/go/netcfg.go:netcfgVersion = 1` | `sdk/go/header_mirrors_test.go`; the static and DHCP blocks v0.5.2-alpha wrote, `test/data/eeprom/`, read by `test_netcfg_mutate` and written and read back byte for byte by `sdk/go/eeprom_golden_test.go` |
| Persistent layout: EEPROM boot records (confirm, update request, auth) | `include/tfw/boot.h` | `include/tfw/boot.h:TFW_BOOT_RECORDS_VERSION = 1` (no version byte: the magic is the version slot, so a record with today's magic is version 1 and a later layout takes a new magic) | under `make boot-test`, each against records in `test/data/boot-records/` named with the release that wrote them: `test/unit/boot/test_boot_request.c` (the update-session request, honoured by the current tfw-boot), `test/unit/boot/test_boot_swap.c` (the confirm request, with the trailer it names and the Sig_structure it was signed over, settling the trial in `boot/boot_swap.c`), `test/unit/boot/test_boot_l0_esp32.c` (the ESP32 activate authorizations in both modes and the confirm request, with the image key they were signed with, taken by `boot/hal/esp32/l0_gate.c`) |
| Persistent layout: the external store | `src/core/ota_store.h`, `src/core/ota_stage.h` | `include/tfw/boot.h:TFW_STAGE_MARK_VERSION = 1` for the MARK, authorization and mode byte (the magic is the version slot, as for the boot records); the staged image carries its own trailer version | `test/unit/boot/test_boot_stage.c` under `make boot-test` (the store's MARK, authorization and mode byte in `test/data/boot-records/`, named with the release that wrote them, taken by the current tfw-boot), `make integration-test-boot-upgrade` (the update from the previous release's image, below) |
| Attestation evidence: ATTEST response | `include/tfw/protocol.h` | `include/tfw/protocol.h:TFW_ATTEST_VERSION = 1` | `sdk/go/attest_golden_test.go` (responses recorded from `tfwsim` in `sdk/go/testdata/attest/`, named with the release they were recorded at) |
| Attestation evidence: alias certificate | `src/caps/alias.c`, `src/caps/alias_tmpl.h` | none (the claims-set version is chosen at link time: `src/caps/alias_tmpl_v1.c`, `src/caps/alias_tmpl_v2.c`, or `src/caps/alias_tmpl_v3.c` with `ALIAS_UCCS_V3=1`) | `sdk/go/appevidence_test.go` |
| Attestation evidence: UCCS claims | `src/caps/uccs_v2.h`, `src/caps/uccs_v3.h`, `sdk/go/appevidence.go` | `src/caps/uccs_v2.h:TFW_UCCS_VERSION = 2` (version 3, `src/caps/uccs_v3.h`, has no version constant: a verifier tells it from versions 1 and 2 by oemid and hwmodel) | `sdk/go/appevidence_test.go` |
| Attestation evidence: DICE PSA token (TF-M) | `include/tfw/dice_psa.h` | `include/tfw/dice_psa.h:TFW_DICE_PSA_VERSION = 1` | `xkms/avr/tz_partition_golden_test.go` under `make xkms-test` (golden tokens in `xkms/avr/testdata/dice-psa/`, named with the release they stand for) |

## The update from the previous release

`make integration-test-boot-upgrade`, part of `make integration-test-boot`,
boots under simavr the store row's application image as each earlier release
recorded it (`test/data/release-images/`, named with the release), signed
with the trailer that release wrote. From the host the Go SDK stages this build's image into it and
activates it; the current tfw-boot takes it from the external store and the
EEPROM the earlier image left, the new image comes up on trial, is confirmed
and settles. The run fails if the earlier image does not boot, does not answer
the current SDK, or leaves a store or EEPROM the current code does not take.

`make boot-release-image RELEASE=<tag>` records a release's image as
`<tag>-atmega2560-store.bin`; `RELEASE` defaults to `v$(VERSION)`. A
recorded image is never replaced: the target, and `boot-release-image-run`
beneath it, refuse before building anything when the file exists, and refuse a
name that does not start with `v` or holds a `/`, which the upgrade run would
not read. The store-row image built from v0.5.2-alpha's own tree is
byte-identical to the recorded v0.4.0-alpha file, so that file stands for both
releases and there is no second copy. A release whose image differs from every
recorded one gets its own file.
