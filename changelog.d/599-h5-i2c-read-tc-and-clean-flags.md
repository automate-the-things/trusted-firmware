### Added

- **An STM32H5 I2C read is tested to end on TC, and a good transfer to clear
  its flags** (#599). `test/unit/test_stm32h5_i2c.c` gives a read whose last
  byte arrives but whose transfer-complete flag never comes: it times out and
  still sends STOP; and a good write-then-read ends with ISR clear, STOPF
  included (`src/hal/cortex-m/stm32h5/hal_bus.c`). Test only; the driver is
  unchanged.
