### Added

- **The STM32H5 USART3 console rings are tested past their first wrap** (#599).
  `test/unit/test_stm32h5_uart_usart3.c` moves both 64-byte rings to index 60,
  then receives and queues ten more bytes: they are read and sent byte for byte
  in order, and the transmit interrupt is dropped only once the ring is empty
  (`src/hal/cortex-m/stm32h5/hal_uart.c`). Test only; the driver is unchanged.
