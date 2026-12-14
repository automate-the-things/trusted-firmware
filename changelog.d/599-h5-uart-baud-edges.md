### Added

- **The STM32H5 console UART is tested at both edges of its baud divider**
  (#599). `test/unit/test_stm32h5_uart.c` starts the console at 4129032 baud
  (BRR 16) and refuses one baud more, and refuses 976 baud (a divider past 16
  bits) without writing the USART while 977 baud starts it
  (`src/hal/cortex-m/stm32h5/hal_uart.c`, `src/hal/cortex-m/stm32h5/h5_calc.h`).
  Test only; the driver is unchanged.
