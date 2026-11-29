### Added

- **The STM32H5 console UART rings are tested full after a wrap** (#599).
  `test/unit/test_stm32h5_uart.c` moves each ring's tail to slot 40 and fills
  it: the transmit ring refuses the 64th byte and sends the 63 in order, and
  the receive ring drops the 64th and reads the 63 back in order
  (`src/hal/cortex-m/stm32h5/hal_uart.c`). Test only; the driver is unchanged.
