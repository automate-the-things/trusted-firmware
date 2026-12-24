### Added

- **The `ele` row of the FRDM-IMX95-PRO M7** (row `imx95`, Refs #1440).
  `make firmware BOARD=frdm-imx95-m7 CRYPTO=ele` links the EdgeLock enclave
  provider (`src/crypto/ele/`) beside the `soft` row, and the provider now
  reports tier 5, `TFW_CRYPTO_SOC_ENCLAVE`. Built, not run: the board's MU
  base is still zero, so the provider's init refuses and sends nothing.
