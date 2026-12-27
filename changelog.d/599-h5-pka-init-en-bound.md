### Added

- **The STM32H5 PKA init's EN write bound is tested** (#599).
  `test/unit/test_h5_pka.c` now pins that init takes an EN that sticks on the
  200000th write and gives up after exactly 200000 writes of one that never
  sticks (`src/crypto/stm32h5/h5_pka.c`). Test only; the driver is unchanged.
