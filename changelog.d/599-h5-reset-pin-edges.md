### Added

- **The STM32H5 reset cause is tested with the pin's flag beside an undefined
  bit and beside both watchdogs** (#599). `test/unit/test_stm32h5_reset.c`
  decodes and takes PINRSTF beside each bit the header does not define, RMVF
  included: unknown, and RCC_RSR reads back RMVF; and IWDGRSTF, WWDGRSTF and
  PINRSTF together: a watchdog reset with or without the marker
  (`src/hal/cortex-m/stm32h5/soc_reset.c`). Test only; the driver is unchanged.
