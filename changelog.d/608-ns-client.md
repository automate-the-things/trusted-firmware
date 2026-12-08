### Added

- **Two crypto tier values** (owner question 323, ADR #15 question 5, re-landed
  from the closed PR #1314): `TFW_CRYPTO_TRUSTZONE` (4), a key isolated by the
  core's TrustZone-M secure state (RP2350, STM32H5 under TF-M), and
  `TFW_CRYPTO_SOC_ENCLAVE` (5), a key in an SoC enclave such as EdgeLock ELE,
  mirrored in `sdk/go` as `tfw.CryptoTrustZone` and `tfw.CryptoSoCEnclave`.
  The tiers name categories of root of trust, not a ranking; the existing
  values keep their numbers.
