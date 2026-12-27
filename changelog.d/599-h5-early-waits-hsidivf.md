### Added

- **The STM32H5 early hook's HSIDIVF wait is tested** (#599).
  `test/unit/test_stm32h5_soc.c` now holds RCC_CR HSIDIVF clear after the
  divider write until the fourth access, and pins that the early hook polls
  that flag, not HSIRDY or the HSIDIV field
  (`src/hal/cortex-m/stm32h5/hal_soc.c`). Test only; the driver is unchanged.
