### Added

- **The i.MX 95 LPUART7 console rings are tested past their first wrap** (#599).
  `test/unit/test_imx95_hal.c` moves both 64-byte rings to index 60, then
  receives and queues eight more bytes: they are read and sent byte for byte
  in order, and the transmit interrupt is dropped once the ring is empty
  (`src/hal/cortex-m/imx95/hal_uart.c`). Test only; the driver is unchanged.
