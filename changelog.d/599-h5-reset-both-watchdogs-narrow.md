### Added

- **The STM32H5 reset-cause decode is tested on words with three or more
  flags** (#599). `test/unit/test_stm32h5_reset.c` checks that both watchdog
  flags beside any other bit but the pin's read as unknown, and that of the 64
  words over the six cause flags only the single causes decode, nine without
  the marker and eleven with it (`src/hal/cortex-m/stm32h5/soc_reset.c`). Test
  only; the driver is unchanged.
