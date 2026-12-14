### Added

- **The i.MX 95 LPUART divisor is tested at a half-way quotient** (#599).
  `test/unit/test_imx95_soc_calc.c` now pins that 800 baud at 24 MHz, 937.5
  clocks a divisor at x32, rounds up and takes the exact x30 SBR 1000
  (`src/hal/cortex-m/imx95/soc_calc.c`). Test only; the driver is unchanged.
