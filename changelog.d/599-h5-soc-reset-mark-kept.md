### Added

- **The STM32H5 reset mark is tested across the early hook and the watchdog
  arm** (#599). `test/unit/test_stm32h5_soc.c` sets a mark before each call:
  the early hook leaves a panic mark as it was, and the arm replaces a
  reset-request mark with the watchdog's instead of adding to it
  (`src/hal/cortex-m/stm32h5/hal_soc.c`). Test only; the driver is unchanged.
