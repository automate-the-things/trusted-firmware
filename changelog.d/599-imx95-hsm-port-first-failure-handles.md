### Added

- **The i.MX 95 HSM port's A1 first failure and A4 handles are tested** (#599).
  `test/unit/test_imx95_hsm_port.c` refuses both the PHYs' reset and their
  power-off: A1 answers the reset's refusal, not the power domain's; and an A4
  wipe opens the key store on the session it opened with the store's id and
  nonce, then closes key management, the store and the session each by the
  handle it got (`src/hal/cortex-m/imx95/hsm_port.c`). Test only; the port is
  unchanged.
