### Added

- **The STM32H5 ADC calibration wait's bound is tested** (#599).
  `test/unit/test_stm32h5_adc.c` now has its model clear a hung ADCAL after a
  set number of CR reads, and pins that a calibration ending on the last poll
  brings the converter up while one ending a poll later is a timeout that never
  enables it (`src/hal/cortex-m/stm32h5/hal_adc.c`). Test only; the driver is
  unchanged.
