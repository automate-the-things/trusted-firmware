### Fixed

- **The STM32H5 busy-wait never waits shorter than asked** (#599).
  `tfw_h5_spins_us` in `src/hal/cortex-m/stm32h5/h5_calc.h` divided the clock
  to whole MHz before multiplying, so a clock that is not a whole MHz waited
  short (999999 Hz for 1 us did not wait at all) and a product past 32 bits
  wrapped; it now rounds up and saturates. At the 64 MHz the board runs, every
  wait is unchanged. Tested in `test/unit/test_stm32h5_calc.c`.
