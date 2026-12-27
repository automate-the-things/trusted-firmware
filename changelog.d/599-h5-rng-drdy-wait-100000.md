### Added

- **The STM32H5 RNG read's DRDY wait is tested at its bound** (#599).
  `test/unit/test_stm32h5_rng.c` now pins that a word whose DRDY sets on the
  100000th RNG_SR poll is taken, and one that sets on the 100001st is refused
  with the caller's word kept (`src/hal/cortex-m/stm32h5/hal_rng.c`). Test
  only; the driver is unchanged.
