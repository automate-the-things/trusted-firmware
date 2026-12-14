### Added

- **The i.MX 95 LPI2C master is tested on a NACK that halts its STOP**
  (#599). `test/unit/test_imx95_lpi2c.c` models a NACK that lands as the STOP
  comes up, with the STOP still queued and no SDF: the transfer flushes,
  queues a second STOP and reports NACK rather than timing out, and the next
  transfer goes out whole (`src/hal/cortex-m/imx95/hal_bus.c`). Test only;
  the driver is unchanged.
