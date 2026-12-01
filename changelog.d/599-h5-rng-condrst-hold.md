### Added

- **The STM32H5 RNG recovery's CONDRST wait is tested** (#599).
  `test/unit/test_stm32h5_rng.c` now holds CONDRST set after the pulse, and
  pins that the recovery waits for it to read 0 for at most 100000 polls and
  fails the read past that (`src/hal/cortex-m/stm32h5/hal_rng.c`). Test only;
  the driver is unchanged.
