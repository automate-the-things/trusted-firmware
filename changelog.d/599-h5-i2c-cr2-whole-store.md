### Added

- **The STM32H5 I2C master's CR2 word is tested whole** (#599).
  `test/unit/test_stm32h5_i2c.c` checks the CR2 a write and a write-then-read
  leave: the address byte, that phase's own NBYTES, RD_WRN only on the read,
  AUTOEND and RELOAD clear; a 2-byte write then a 1-byte read reads one byte
  (`src/hal/cortex-m/stm32h5/hal_bus.c`). Test only; the driver is unchanged.
