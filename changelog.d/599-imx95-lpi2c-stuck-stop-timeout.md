### Added

- **The i.MX 95 LPI2C stuck STOP after a NACK is tested** (#599).
  `test/unit/test_imx95_lpi2c.c` now has its model hold a STOP unsent, and
  pins that a refused address whose STOP never goes out ends TFW_ERR_TIMEOUT
  with the STOP flushed (`src/hal/cortex-m/imx95/hal_bus.c`). Test only; the
  driver is unchanged.
