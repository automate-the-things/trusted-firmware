### Fixed

- **The STM32H5 RMII pins are push-pull whatever the last image left** (#599).
  `eth_pin` in `src/hal/cortex-m/stm32h5/hal_eth_mdio.c` set mode, speed, pull
  and function but not the output type, so a pin left open-drain by earlier
  code stayed open-drain and could not drive TX_EN, TXD0/1 or MDC high; it now
  clears the pin's OTYPER bit, as `tfw_hal_gpio_mode` does, and leaves every
  other pin's bit. Tested in `test/unit/test_h5_eth_mdio_regs.c`.
