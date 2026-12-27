### Added

- **The i.MX 95 S2 poll's unknown-MU guard is tested** (#599).
  `test/unit/test_imx95_hsm_intake.c` now polls with the enclave MU's base
  zero and an S2 event waiting, and pins that the poll returns nothing, opens
  no session and reads or writes no register, not even at address zero
  (`src/hal/cortex-m/imx95/hsm_intake.c`). Test only; the driver is unchanged.
