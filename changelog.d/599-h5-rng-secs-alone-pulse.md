### Added

- **The STM32H5 RNG's unlatched seed error is tested** (#599).
  `test/unit/test_stm32h5_rng.c` now scripts SECS with no SEIS at the init's
  status read and at the read's first status, and pins one CONDRST pulse and
  one status write each time, with the init succeeding and the word returned
  (`src/hal/cortex-m/stm32h5/hal_rng.c`). Test only; the driver is unchanged.
