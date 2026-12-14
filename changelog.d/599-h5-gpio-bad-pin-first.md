### Added

- **A STM32H5 gpio mode on a pin that does not exist is tested to be a bad
  pin, whatever the mode** (#599). `test/unit/test_stm32h5_gpio.c` asks bank 9
  pin 0 and bank F pin 16 for two modes outside the three: each is
  TFW_ERR_BAD_PIN, not TFW_ERR_UNSUPPORTED, and no clock or MODER bit is
  written (`src/hal/cortex-m/stm32h5/hal_gpio.c`). Test only; the driver is
  unchanged.
