### Added

- **A second STM32H5 USART3 console init is tested to empty the receive ring**
  (#599). `test/unit/test_stm32h5_uart_usart3.c` receives a byte, initialises
  again, and reads: nothing comes back, and the first byte read is the one
  received after the second init (`src/hal/cortex-m/stm32h5/hal_uart.c`). Test
  only; the driver is unchanged.
