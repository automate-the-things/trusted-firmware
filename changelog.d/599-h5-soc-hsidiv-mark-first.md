### Added

- **The STM32H5 early hook and watchdog arm are tested off the reset path**
  (#599). `test/unit/test_stm32h5_soc.c` runs the early hook with RCC_CR
  HSIDIV at HSI/4 and HSI/8: both bits are cleared to HSI/1; and records the
  reset mark at each IWDG key write: the watchdog mark is in before the start
  key (`src/hal/cortex-m/stm32h5/hal_soc.c`). Test only; the driver is
  unchanged.
