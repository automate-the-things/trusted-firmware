### Added

- **The i.MX 95 ADC's power-down poll bound is tested** (#599).
  `test/unit/test_imx95_adc.c` now has its register model take a set number of
  MSR polls to report power-down, and pins that power-down reached on the
  100000th poll is calibrated and read while one a poll later times out before
  calibration (`src/hal/cortex-m/imx95/hal_adc.c`). Test only; the driver is
  unchanged.
