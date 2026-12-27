### Added

- **The STM32H5 watchdog arm's update wait is tested bit by bit** (#599).
  `src/hal/cortex-m/stm32h5/test/test_h5_hal_soc.c` now has its IWDG_SR model
  set one status bit at a time, and pins that each of PVU, RVU, WVU and EWU
  alone holds the reload key until it clears while ONF does not
  (`src/hal/cortex-m/stm32h5/hal_soc.c`). Test only; the driver is unchanged.
