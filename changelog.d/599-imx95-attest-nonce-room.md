### Added

- **The i.MX95 enclave attestation nonce bound is tested at its edge** (#599).
  `test/unit/test_imx95_ele_mu.c` now places a 16-byte nonce ending on the word
  before the CRC word, sent whole, and a 4-byte nonce on that last field word,
  sent, where a 16-byte one is refused as a bad layout
  (`src/hal/cortex-m/imx95/ele_mu.c`). Test only; the driver is unchanged.
