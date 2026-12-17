### Added

- **`DeviceLayers` in `sdk/go`** (row `manifest-device-layers`, #1555 slice 4): decodes a version-3 claims set into each measured layer's fs-name and sha-256 measurement, in the order the device wrote them, and the hardware root's oemid (PEN 29377) and hwmodel. Only a complete set decodes: oemid must be PEN 29377, hwmodel exactly 8 bytes, the evidence CoSWID must carry tag-id, tag-version, software-name, entity (tag-creator) and software-version, and the layers must include `"fw"`. A malformed or incomplete set is an `*EvidenceError` (`errors.Is` `ErrBadFormat`), never a partial result; a version-1 or version-2 set, which carries no oemid and whose one `"app"` file names no layer, is refused.

### Changed

- **`ApplicationEvidence` on a version-3 claims set** answers the `"app"` layer, and refuses an image without one rather than answer the firmware's hash. Versions 1 and 2 answer as before; `SecurityEventDigest` reads the version-3 HSM set's `"a6"` entry as it does version 2's.
- **A claims set without oemid and hwmodel is accepted only as the device writes it**: `ApplicationEvidence` and `SecurityEventDigest` take a version-1 or version-2 set only with exactly the claims (`eat_nonce`, `ueid`, `measurements`, and for version 2 `eat_profile` and `submods`) and evidence CoSWID items `src/caps/uccs.c` and `uccs_v2.c` write; an `"a6"` without the version-2 `eat_profile`, a payload, or a `software-version` is an `*EvidenceError`.
