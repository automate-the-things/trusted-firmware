### Added

- **The STM32H5 wait-state and watchdog arithmetic is tested at its edges**
  (#599). `test/unit/test_stm32h5_calc.c` takes the VOS3 flash wait states at
  0 Hz, 1 Hz and one hertz past 40 and 60 MHz, and asks the IWDG for periods
  whose tick count passes 32 bits: refused with the outputs untouched, not
  wrapped to a short period (`src/hal/cortex-m/stm32h5/h5_calc.h`). Test only;
  the driver is unchanged.
