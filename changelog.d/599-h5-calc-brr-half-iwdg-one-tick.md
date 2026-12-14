### Added

- **Host tests for the STM32H5 USART BRR half rounding and the IWDG's
  one-tick reload** (#599). `test_stm32h5_calc` now pins that the USART
  divider rounds an exact half up and checks its 16..0xFFFF range on the
  rounded value, and that a one-tick watchdog period is reload 0 on the
  finest divider (`src/hal/cortex-m/stm32h5/h5_calc.h`).
  Test-only: no firmware changes.
