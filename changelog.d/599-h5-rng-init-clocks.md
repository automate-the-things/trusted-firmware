### Added

- **The STM32H5 RNG init is tested on its clocks** (#599).
  `test/unit/test_stm32h5_rng.c` runs the init with an HSI48 that never
  becomes ready: it fails and leaves the RNG unclocked and off; and with
  other RCC and RNG_CR bits already set: it adds only HSI48ON, the RNG clock
  enable and RNGEN (`src/hal/cortex-m/stm32h5/hal_rng.c`). Test only; the
  driver is unchanged.
