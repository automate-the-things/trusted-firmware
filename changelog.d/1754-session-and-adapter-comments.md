### Changed

- **Comments and the ESP32-P4 page say what the code does** (Refs #1754). The
  xkms adapter's `Capabilities` comment says when `Attestation` is true, and
  `xkms/go.mod` names go-quicbaas as the module's intended importer.
  `boot_stage.c` says that the pages between a staged image's body and its
  trailer keep older bytes, which the measurement does not cover.
  `auth_session_none.c` says which images link it. The ESP32-P4 PoE page tells
  the `CRYPTO=none` bench image from the default `hmac-p256` one.

### Fixed

- **`TestFirmwareCaps` on an ESP32-P4 with no UDS in eFuse** (Refs #1754). The
  row wanted both algorithms from a part that reports none. It now expects none
  when that board's `ATTEST` answers NOT_PROVISIONED, and both otherwise; no
  other board's expectation changes.
