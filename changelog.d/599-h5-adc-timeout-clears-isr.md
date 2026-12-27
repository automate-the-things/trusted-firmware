### Added

- **The STM32H5 ADC's timeout-path ISR clear is tested** (#599).
  `test/unit/test_stm32h5_adc.c` now ends a hung, unstoppable conversion just
  as the read gives up and pins that the read times out with only ADRDY left
  in ISR (`src/hal/cortex-m/stm32h5/hal_adc.c`). Test only; the driver is
  unchanged.
