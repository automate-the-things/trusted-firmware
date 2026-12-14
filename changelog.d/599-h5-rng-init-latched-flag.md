### Added

- **The STM32H5 RNG init's recovery of a latched flag is tested** (#599).
  `test/unit/test_stm32h5_rng.c` now scripts a seed error and a clock error
  left latched at the init's status read, and pins that each is cleared (a
  CONDRST pulse for the seed error only) and the init succeeds
  (`src/hal/cortex-m/stm32h5/hal_rng.c`). Test only; the driver is unchanged.
