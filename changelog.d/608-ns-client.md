### Added

- **Two crypto tier values** (owner question 323, ADR #15 question 5, re-landed
  from the closed PR #1314): `TFW_CRYPTO_TRUSTZONE` (4), a key isolated by the
  core's TrustZone-M secure state (RP2350, STM32H5 under TF-M), and
  `TFW_CRYPTO_SOC_ENCLAVE` (5), a key in an SoC enclave such as EdgeLock ELE,
  mirrored in `sdk/go` as `tfw.CryptoTrustZone` and `tfw.CryptoSoCEnclave`.
  The tiers name categories of root of trust, not a ranking; the existing
  values keep their numbers.
- **The non-secure client of the DICE partition** (#608 slice 5): `src/tz/dice_client_psa.c` answers `ATTEST`, `ATTEST_CERT` and `ATTEST_CSR` through `psa_call`, using the same bytes as the soft tier, and reports the TrustZone tier. `test_dice_client_psa` runs the client, partition, core and provider end to end on the host. `TFM_NS=1` selects the client on the STM32H573I-DK; the default is 0.
- **The DICE client checks before it reads** (Refs #608): `ATTEST_CERT` refuses a short header from the partition with `TFW_ERR_CRYPTO` before reading any of it, and static asserts tie every client buffer to `include/tfw/dice_psa.h`.
