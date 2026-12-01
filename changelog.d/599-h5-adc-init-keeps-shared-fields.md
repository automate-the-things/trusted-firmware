### Added

- **Host tests for the STM32H5 ADC init leaving shared register fields
  alone** (#599, `src/hal/cortex-m/stm32h5/hal_adc.c`).
  `test_stm32h5_adc` now pins that `tfw_hal_adc_init` keeps other owners'
  GPIO clock enables and RNG/CEC/CKPER kernel-clock selections in RCC, and
  the VREFEN, VSENSESEL and VBATSEL bits of ADC12_CCR. Test-only: no firmware
  changes.
