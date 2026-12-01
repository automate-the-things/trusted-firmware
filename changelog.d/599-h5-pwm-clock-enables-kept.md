### Added

- **The STM32H5 PWM's clock enables are tested to keep their neighbours** (#599).
  `test/unit/test_stm32h5_pwm.c` starts with other APB1L enables (the tone's
  TIM3, the console's USART3) and other GPIO banks on: the first write adds
  only TIM5 and the pin's bank, and a stop adds only the pin's bank
  (`src/hal/cortex-m/stm32h5/hal_pwm.c`). Test only; the driver is unchanged.
