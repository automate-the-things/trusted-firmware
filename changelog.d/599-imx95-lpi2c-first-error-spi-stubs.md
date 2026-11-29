### Added

- **The i.MX 95 LPI2C is tested to keep a transfer's first error, and its SPI
  and 1-Wire stubs to refuse** (#599). `test/unit/test_imx95_lpi2c.c` raises a
  FIFO error on the second byte after a NACK on the first that shows only with
  the STOP: the transfer reports INTERNAL, flushed once and ended by one STOP;
  and calls every SPI and 1-Wire entry point: each answers unsupported, leaves
  the caller's buffers as they were and touches no register
  (`src/hal/cortex-m/imx95/hal_bus.c`). Test only; the driver is unchanged.
