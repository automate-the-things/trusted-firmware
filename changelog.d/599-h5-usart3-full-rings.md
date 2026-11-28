### Added

- **The STM32H5 NUCLEO console's full rings are tested** (#599).
  `test/unit/test_stm32h5_uart_usart3.c` receives 64 bytes through USART3's
  interrupt: 63 are read back in order and the 64th is dropped; and queues 64
  bytes to send: the 64th is refused, the 63 go out through USART3's TDR in
  order, and tx_idle stays 0 with TC set until the ring is empty
  (`src/hal/cortex-m/stm32h5/hal_uart.c`). Test only; the driver is unchanged.
