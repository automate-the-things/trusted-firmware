### Added

- **An STM32H5 I2C NACK that comes with a bus error is tested as a NACK**
  (#599). `test/unit/test_stm32h5_i2c.c` sets NACKF and BERR in one ISR read
  and checks the transfer reports TFW_ERR_NACK and is stopped
  (`src/hal/cortex-m/stm32h5/hal_bus.c`). Test only; the driver is unchanged.
