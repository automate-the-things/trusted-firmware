### Added

- **The STM32H5 tone divider's fastest rate is tested** (#599).
  `test/unit/test_stm32h5_calc.c` now pins that two timer counts a match
  (ARR 1) is taken, at exactly a quarter of the clock and at a rate that
  rounds up to it, and that a rate rounding to one count is refused with the
  outputs untouched (`src/hal/cortex-m/stm32h5/h5_calc.h`). Test only; the
  arithmetic is unchanged.
