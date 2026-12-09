### Fixed

- **The STM32H5 tone pin is push-pull whatever the last image left** (#599).
  `tfw_hal_tone_start` in `src/hal/cortex-m/stm32h5/hal_tone.c` set PB5's
  function, pull and mode but not its output type, and the tone command never
  passes the pin through `tfw_hal_gpio_mode`, so a pin left open-drain by
  earlier code stayed open-drain and the timer's toggle could not drive it
  high; start now clears the pin's OTYPER bit and leaves every other pin's bit.
  Tested in `test/unit/test_stm32h5_tone.c`.
