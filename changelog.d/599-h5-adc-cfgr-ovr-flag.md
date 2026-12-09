### Added

- **The STM32H5 ADC's CFGR and overrun flag are tested** (#599).
  `test/unit/test_stm32h5_adc.c` checks that init leaves CFGR at its reset
  value plus OVRMOD (JQDIS kept), and that a read clears an overrun left
  flagged before it converts, so ISR holds ADRDY, EOC and EOS only
  (`src/hal/cortex-m/stm32h5/hal_adc.c`). Test only; the driver is unchanged.
