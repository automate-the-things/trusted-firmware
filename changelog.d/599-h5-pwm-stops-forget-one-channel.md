### Added

- **STM32H5 PWM stops are tested across channels** (#599).
  `test/unit/test_stm32h5_pwm.c` stops four live TIM5 channels in turn, each
  one turning off with its preload, and stops channel one after channel two
  was stopped and restarted (`src/hal/cortex-m/stm32h5/hal_pwm.c`). Test only;
  the driver is unchanged.
