### Added

- **The STM32H5 tone start is tested over registers others have set** (#599).
  `test/unit/test_stm32h5_tone.c` starts a tone over a CCMR1 and CCER with
  stale channel-2 bits and the other channels on, and over RCC and AFRL values
  other drivers left: channel 2's bits are cleared and set afresh, PB5's
  function is replaced, and every other channel, clock enable and pin function
  is kept (`src/hal/cortex-m/stm32h5/hal_tone.c`). Test only; the driver is
  unchanged.
