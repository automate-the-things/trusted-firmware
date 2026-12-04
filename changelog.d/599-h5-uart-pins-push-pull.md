### Fixed

- **The STM32H5 console pins are push-pull whatever the last image left**
  (#599). `vcp_pins` in `src/hal/cortex-m/stm32h5/hal_uart.c` set the console
  pins' function and mode but not their output type, so a TX pin left
  open-drain by earlier code stayed open-drain and could not drive the line
  high; init now clears both pins' OTYPER bits, as `tfw_hal_gpio_mode` does,
  and leaves every other pin's bit. Tested in `test/unit/test_stm32h5_uart.c`.
