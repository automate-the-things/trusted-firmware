### Added

- **The STM32H5 PWM is tested at the edges of the pins it accepts** (#599).
  `test/unit/test_stm32h5_pwm.c` drives pin 15, the last of a bank, and GPIOI,
  the last bank: each is accepted, clocked, routed to TIM5 and stopped low
  (`src/hal/cortex-m/stm32h5/hal_pwm.c`). Test only; the driver is unchanged.
