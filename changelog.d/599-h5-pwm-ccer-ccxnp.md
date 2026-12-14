### Fixed

- **The STM32H5 PWM clears a channel's CCxNP** (#599). `tfw_h5_pwm_ccer` in
  `src/hal/cortex-m/stm32h5/h5_calc.h` cleared only CCxE and CCxP, so a CCxNP
  left set in TIM5's CCER survived a PWM write and stop, though an output
  channel keeps it clear (RM0481's TIMx_CCER, to confirm there) and the tone
  driver already clears CC2NP; it now clears all three for its channel and
  keeps the other channels' bits. A CCER with no CCxNP set is unchanged.
  Tested in `test/unit/test_stm32h5_pwm.c`.
