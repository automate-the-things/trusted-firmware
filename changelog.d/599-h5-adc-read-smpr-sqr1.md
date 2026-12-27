### Added

- **The STM32H5 ADC read is tested over another owner's sample times and
  sequence** (#599). `test/unit/test_stm32h5_adc.c` presets every SMPR1 and
  SMPR2 field and a four-conversion SQR1: a read sets only its own channel's
  sample time and leaves a sequence of exactly its one channel
  (`src/hal/cortex-m/stm32h5/hal_adc.c`). Test only; the driver is unchanged.
