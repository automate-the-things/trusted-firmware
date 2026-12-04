### Added

- **Host tests for the STM32H5 busy-wait spins' round-up** (#599,
  `src/hal/cortex-m/stm32h5/h5_calc.h`). `test_stm32h5_calc_spins` now pins
  that tfw_h5_spins_us carries the part MHz and rounds the wait up, so it is
  never shorter than asked (64999999 Hz for 10 ms is 650000 spins), that
  1 MHz gives one spin per microsecond, and that a zero-microsecond wait
  gives 0 spins. Test-only: no firmware changes.
