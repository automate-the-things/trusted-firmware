### Added

- **The STM32H5 ADC's conversion wait is tested at its bound** (#599).
  `test/unit/test_stm32h5_adc.c` ends a hung conversion on exactly the last
  poll the EOC wait allows: the read returns its value; and one poll later:
  the read is a timeout and its value is not written
  (`src/hal/cortex-m/stm32h5/hal_adc.c`). Test only; the driver is unchanged.
