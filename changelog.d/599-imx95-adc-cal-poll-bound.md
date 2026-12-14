### Added

- **The i.MX 95 ADC's calibration poll bound is tested at its edge** (#599).
  `test/unit/test_imx95_adc.c` models a calibration that stays busy for a set
  number of polls: one that ends on the 2000000th poll is used and the next
  read converts; one that would end on the 2000001st times out, is left
  powered down with the convert clock unset, and every read answers the
  timeout (`src/hal/cortex-m/imx95/hal_adc.c`). Test only; the driver is
  unchanged.
